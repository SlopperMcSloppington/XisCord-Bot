// SPDX-License-Identifier: GPL-3.0-only
#include "native/backend.hpp"
#include <cassert>
#include <cstdio>

#include "native/upload.hpp"
#include "gateway.hpp"
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static void attachments() {
    using Snapshot=xc::FileSnapshot;
    using Result=Snapshot::Result;
    char temp[]="/tmp/xiscord-files-XXXXXX";
    assert(::mkdtemp(temp));
    const std::string root=temp,dir=root+"/docs",path=dir+"/note";
    assert(::mkdir(dir.c_str(),0700)==0);
    const int source=::open(path.c_str(),O_CREAT|O_RDWR|O_EXCL,0600);
    assert(source>=0 && ::write(source,"reviewed",8)==8);
    assert(::symlink(dir.c_str(),(root+"/alias").c_str())==0);
    assert(::symlink(path.c_str(),(dir+"/link").c_str())==0);
    assert(::mkfifo((dir+"/fifo").c_str(),0600)==0);
    for(const auto &invalid:{root+"/alias/note",dir+"/link",dir+"/fifo",dir,
                            dir+"/../docs/note",path+std::string("\0other",6),std::string("relative")}) {
        Snapshot file;
        assert(file.capture(invalid)==Result::Invalid && !file.sealed());
    }
    Snapshot selected,clipboard;
    assert(selected.capture(path,7)==Result::TooLarge);
    assert(selected.capture(path)==Result::Ok && selected.sealed());
    assert(clipboard.capture(path,8,source)==Result::Ok);
    struct stat info{};
    assert(::fstat(source,&info)==0);
    assert(::pwrite(source,"modified",8,0)==8);
    const timespec times[]{info.st_atim,info.st_mtim};
    assert(::futimens(source,times)==0 && ::close(source)==0);
    assert(::unlink(path.c_str())==0 && ::symlink("/dev/null",path.c_str())==0);
    char bytes[16]{};
    for(auto copy:{&selected,&clipboard}) {
        assert(copy->read(bytes,16,0)==8 && std::string(bytes,8)=="reviewed");
        assert(copy->read(bytes,3,2)==3 && std::string(bytes,3)=="vie");
        assert(copy->read(bytes,1,8)==0 && copy->read(bytes,1,-1)==-1);
    }
    Snapshot empty,large;
    const auto extra=dir+"/empty";
    const int fd=::open(extra.c_str(),O_CREAT|O_RDWR|O_EXCL,0600);
    assert(fd>=0 && empty.capture(extra)==Result::Ok && empty.read(bytes,1,0)==0);
    std::string data(2*65536+37,'a'),seen;
    data[65536]='b';
    data.back()='c';
    assert(::pwrite(fd,data.data(),data.size(),0)==ssize_t(data.size()));
    Snapshot streamed;
    assert(streamed.capture(extra,Snapshot::limit,-1,[](const char*,size_t){return false;})==Result::Invalid);
    assert(!streamed.sealed());
    assert(streamed.capture(extra,Snapshot::limit,-1,[&](const char *buf,size_t n){
        seen.append(buf,n);return true;
    })==Result::Ok && streamed.sealed() && seen==data);
    assert(::ftruncate(fd,Snapshot::limit+1)==0 && large.capture(extra)==Result::TooLarge);
    assert(::close(fd)==0);
    std::filesystem::remove_all(root);
    std::puts("PASS  No symlinks, bounded file selection and sealed attachment snapshots");
}

int main() {
    attachments();
    using namespace xc;
    assert(emoji_labels(U"before ❤️ ❤ after")==U"before :heart: :heart: after");
    assert(emoji_labels(U"🔥😂💀")==U":fire::joy::skull:");
    assert(emoji_labels(U"👩🏽‍💻 ok 👍🏿")==U":woman_technologist::skin-tone-4: ok :thumbsup::skin-tone-6:");
    assert(emoji_labels(U"🇬🇧 1️⃣ ❤️‍🔥")==U":flag_gb: :one: :heart_on_fire:");
    assert(emoji_labels(U"中文 é # 2026 * © ™ ❤\ufe0e")==U"中文 é # 2026 * © ™ ❤\ufe0e");
    assert(emoji_labels(U"hello ❤\u200dtest")==U"hello :heart:\u200dtest");
    struct Entry {std::u32string_view symbol,name;};
    static constexpr Entry table[]={
#include "native/emoji_names.inc"
    };
    for(const auto &entry:table) {
        auto text=std::u32string(entry.symbol);
        if(text==U"©" || text==U"®" || text==U"™")text+=0xfe0f;
        auto expected=U":"+std::u32string(entry.name)+U":!";
        assert(emoji_labels(text+U"!")==expected);
    }
    std::puts("PASS  All indexed Unicode emoji names, combined emoji and surrounding text");
    const Id guilds="/users/@me/guilds?limit=200";
    assert(allowed_request(guilds,"GET"));
    assert(allowed_request(guilds+"&after=42","GET"));
    assert(allowed_request(guilds+"&after=10000000000000000000","GET"));
    for (auto suffix : {"&after=", "&after=0", "&after=42&other=1", "&after=-2",
                        "&after=100000000000000000000", "&before=123", "0"})
        assert(!allowed_request(guilds+suffix,"GET"));
    assert(!allowed_request(guilds+"&after=42","POST"));
    assert(!allowed_request("/users/@me/channels","GET"));
    assert(allowed_request("/users/@me/channels","POST"));
    for(auto method:{"DELETE","PATCH","PUT"})assert(!allowed_request("/users/@me/channels",method));
    for(auto suffix:{"/","/20","?limit=100","/recipients"})
        assert(!allowed_request(Id("/users/@me/channels")+suffix,"POST"));
    assert(dm_recipient("18446744073709551615","1"));
    for(auto uid:{"","1","01","0","02","2/3","@alice","18446744073709551616","123456789012345678901"})
        assert(!dm_recipient(uid,"1"));
    assert(!dm_recipient("12",""));
    static_assert(botGateway::intents(false)==13953 && botGateway::intents(true)==46721);
    assert(!allowed_request("/channels/20/call/ring","POST"));

    Activity activity;
    assert(activity.next("").server.empty());
    activity.listed("dm");
    assert(activity.next("").server.empty());
    assert(Id(activity.incoming("20","100","dm",false,false,false))=="New direct message");
    assert(!activity.incoming("20","100","dm",false,false,false));
    assert(!activity.incoming("20","101","dm",true,false,false));
    assert(activity.unread.get("20")->n==1);
    activity.listed("10");activity.listed("11");activity.listed("10");
    for (int i=0;i<6;++i)assert(activity.next("").server==(i%2?"11":"10"));
    activity.observe("11","25","200",true);
    activity.observe("11","25","201",true);
    const auto pending=activity.next("");
    assert(pending.server=="11" && pending.channel=="25" && pending.target=="201");
    assert(activity.next("").server=="10");
    assert(activity.next("").server=="11");
    std::puts("PASS  Bot route validation, pagination and fallback scheduling");
}
