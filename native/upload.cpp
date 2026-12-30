// SPDX-License-Identifier: GPL-3.0-only
#include "upload.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace xc {
namespace {
struct Handle {
    int fd;
    ~Handle(){if(fd>=0) ::close(fd);}
};
constexpr int seals=F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL;
constexpr auto budget=4*FileSnapshot::limit;
std::atomic<std::int64_t> reserved{0};

// Pin each directory and resolve exactly one component per openat. A rename
// cannot redirect the remaining walk and O_NOFOLLOW applies at every step.
int openSource(const std::string &path) {
    if(path.empty() || path.front()!='/' || path.back()=='/' ||
       path.find('\0')!=std::string::npos) return -1;
    Handle parent{::open("/",O_PATH|O_DIRECTORY|O_CLOEXEC)};
    for(std::size_t start=1;parent.fd>=0;) {
        const auto end=path.find('/',start);
        const auto part=path.substr(start,end-start);
        if(part=="..") return -1;
        if(end==std::string::npos)
            return ::openat(parent.fd,part.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW|O_NOCTTY);
        start=end+1;
        if(part.empty() || part==".") continue;
        const int next=::openat(parent.fd,part.c_str(),O_PATH|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        ::close(parent.fd);
        parent.fd=next;
    }
    return -1;
}
bool sameTime(timespec a,timespec b) {
    return a.tv_sec==b.tv_sec && a.tv_nsec==b.tv_nsec;
}
bool copyFile(int src,int dst,const struct stat &before,const FileSnapshot::Update &update) {
    char buffer[65536];
    for(off_t offset=0;offset<before.st_size;) {
        const auto count=std::min<off_t>(sizeof buffer,before.st_size-offset);
        auto n=::pread(src,buffer,count,offset);
        if(n<0 && errno==EINTR) continue;
        if(n<=0) return false;
        for(ssize_t done=0;done<n;) {
            auto written=::write(dst,buffer+done,n-done);
            if(written<0 && errno==EINTR) continue;
            if(written<=0) return false;
            done+=written;
        }
        if(update && !update(buffer,static_cast<std::size_t>(n)))return false;
        offset+=n;
    }
    struct stat after{};
    return ::fstat(src,&after)==0 && after.st_size==before.st_size &&
           sameTime(after.st_mtim,before.st_mtim) && sameTime(after.st_ctim,before.st_ctim);
}
}
FileSnapshot::~FileSnapshot() {
    if(fd>=0) {::close(fd);reserved.fetch_sub(length);}
}
FileSnapshot::Result FileSnapshot::capture(const std::string &path,std::int64_t remaining,int clipboard,const Update &update) {
    if(fd>=0 || remaining<0) return Result::Invalid;
    Handle src{clipboard<0?openSource(path) : ::fcntl(clipboard,F_DUPFD_CLOEXEC,0)};
    struct stat before{};
    if(src.fd<0 || ::fstat(src.fd,&before)!=0 || !S_ISREG(before.st_mode) || before.st_size<0)
        return Result::Invalid;
    if(before.st_size>std::min(limit,remaining)) return Result::TooLarge;
    // Drafts across channels and in-flight requests share a bounded allowance.
    const auto n=before.st_size;
    auto used=reserved.load();
    do {
        if(n>budget-used) return Result::Full;
    } while(!reserved.compare_exchange_weak(used,used+n));
    // Release the reservation on every failure, including an interrupted digest.
    struct Reservation {
        std::int64_t bytes;
        ~Reservation(){if(bytes)reserved.fetch_sub(bytes);}
    } reservation{n};
    Handle copy{::memfd_create("xiscord-upload",MFD_CLOEXEC|MFD_ALLOW_SEALING)};
    struct stat frozen{};
    if(copy.fd<0 || ::fchmod(copy.fd,0600)!=0 || !copyFile(src.fd,copy.fd,before,update) ||
       ::fcntl(copy.fd,F_ADD_SEALS,seals)!=0 || ::fstat(copy.fd,&frozen)!=0 || frozen.st_size!=n)
        return Result::Invalid;
    reservation.bytes=0;
    fd=copy.fd;
    copy.fd=-1;
    length=n;
    return Result::Ok;
}
bool FileSnapshot::sealed() const {
    return fd>=0 && ::fcntl(fd,F_GET_SEALS)==seals;
}
std::int64_t FileSnapshot::read(char *out,std::int64_t count,std::int64_t offset) const {
    if(fd<0 || offset<0 || count<0) return -1;
    if(count==0 || offset>=length) return 0;
    ssize_t n;
    do {n=::pread(fd,out,std::min(count,length-offset),offset);} while(n<0 && errno==EINTR);
    return n>0?n:-1;
}
}
