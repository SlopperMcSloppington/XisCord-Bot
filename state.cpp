// SPDX-License-Identifier: GPL-3.0-only
#include "state.hpp"
#include <QtCore/qrandom.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

namespace {
constexpr int maxOptions=65536;
constexpr int flags=O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK;
constexpr int directory=flags|O_DIRECTORY|O_RDONLY;

struct File {
    Q_DISABLE_COPY(File)
    int fd;
    explicit File(int n):fd(n){}
    ~File(){if(fd>=0)::close(fd);}
    int release(){int old=fd;fd=-1;return old;}
};
bool trustedDirectory(int fd,bool last){
    struct stat s{};
    const auto me=::geteuid();
    if(::fstat(fd,&s)||!S_ISDIR(s.st_mode))return false;
    if(last)return s.st_uid==me && (s.st_mode&07777)==0700;
    // A root-owned sticky directory (e.g. /tmp) protects the next entry
    // provided that entry is itself owned by the user or root.
    return (s.st_uid==me || s.st_uid==0) &&
        (!(s.st_mode&0022) || (s.st_uid==0 && (s.st_mode&S_ISVTX)));
}
int pin(const QString &path,bool create){
    if(!path.startsWith('/') || path.contains(QChar::Null))return -1;
    const auto parts=QFile::encodeName(path).split('/');
    File at(::open("/",directory));
    if(!trustedDirectory(at.fd,false))return -1;
    for(int i=1;i<parts.size();++i){
        const auto &part=parts[i];
        if(part.isEmpty()||part=="."||part=="..")return -1;
        int child=::openat(at.fd,part.constData(),directory);
        if(child<0 && errno==ENOENT && create){
            if(::mkdirat(at.fd,part.constData(),0700) && errno!=EEXIST)return -1;
            child=::openat(at.fd,part.constData(),directory);
        }
        ::close(at.fd);
        at.fd=child;
        if(at.fd<0||!trustedDirectory(at.fd,i+1==parts.size()))return -1;
    }
    return at.release();
}
bool regular(const struct stat &s,int limit){
    return S_ISREG(s.st_mode) && s.st_uid==::geteuid() && s.st_nlink==1 &&
        (s.st_mode&07777)==0600 && s.st_size>=0 && s.st_size<=limit;
}
bool checked(int fd,int limit){
    struct stat s{};
    return fd>=0 && !::fstat(fd,&s) && regular(s,limit);
}
bool readFile(int dir,const char *name,QByteArray &bytes,int limit,int tail,bool optional=false){
    struct stat s{};
    if(::fstatat(dir,name,&s,AT_SYMLINK_NOFOLLOW))return optional&&errno==ENOENT;
    if(!regular(s,limit))return false;
    File f(::openat(dir,name,flags|O_RDONLY));
    struct stat now{};
    if(f.fd<0||::fstat(f.fd,&now)||!regular(now,limit)||
       now.st_dev!=s.st_dev||now.st_ino!=s.st_ino)return false;
    const auto count=qMin(int(now.st_size),tail);
    bytes.resize(count);
    return !count || ::pread(f.fd,bytes.data(),count,now.st_size-count)==count;
}
QByteArray suffix(){return QByteArray::number(QRandomGenerator::system()->generate64(),16);}
bool userId(const QByteArray &id){
    return !id.isEmpty() && id.size()<=20 && id.toULongLong()>0 &&
        QByteArray::number(id.toULongLong())==id;
}
}
BotState::BotState(const QString &path,bool create):dir(pin(path,create)){}
BotState::~BotState(){
    if(lock>=0)::close(lock);
    if(dir>=0)::close(dir);
}
bool BotState::acquire(){
    if(dir<0 || lock>=0)return false;
    File guard(::openat(dir,"session.lock",flags|O_RDWR|O_CREAT,0600));
    if(!checked(guard.fd,4096)||::flock(guard.fd,LOCK_EX|LOCK_NB)||!load())return false;
    lock=guard.release();
    error=QSettings::NoError;
    return true;
}
// An empty private marker keeps older clients' strict options.ini format
// readable. Only a confirmed absence selects automatic voice for this bot.
bool BotState::requireVoiceCodes(const QString &bot) const{
    const auto id=bot.toLatin1();
    if(lock<0 || !userId(id))return true;
    const auto name="voice-codes-"+id;
    struct stat s{};
    return ::fstatat(dir,name.constData(),&s,AT_SYMLINK_NOFOLLOW)==0 || errno!=ENOENT;
}
bool BotState::setVoiceCodes(const QString &bot,bool required){
    const auto id=bot.toLatin1();
    if(lock<0 || !userId(id))return false;
    const auto name="voice-codes-"+id;
    struct stat s{};
    if(::fstatat(dir,name.constData(),&s,AT_SYMLINK_NOFOLLOW)==0){
        if(!regular(s,0))return false;
        if(required)return true;
        if(::unlinkat(dir,name.constData(),0))return false;
    }else{
        if(errno!=ENOENT)return false;
        if(!required)return true;
        File file(::openat(dir,name.constData(),flags|O_WRONLY|O_CREAT|O_EXCL,0600));
        if(!checked(file.fd,0)||::fsync(file.fd))return false;
    }
    return ::fsync(dir)==0;
}
FILE *BotState::newLog(QString &name){
    if(lock<0)return nullptr;
    auto file="bot-"+suffix()+".log";
    File f(::openat(dir,file.constData(),flags|O_WRONLY|O_CREAT|O_EXCL,0600));
    if(!checked(f.fd,0))return nullptr;
    FILE *out=::fdopen(f.fd,"w");
    if(out){f.release();name=QString::fromLatin1(file);}
    return out;
}
bool BotState::latestLog(QByteArray &tail) const{
    tail.clear();
    if(dir<0)return false;
    File f(::openat(dir,".",directory));
    DIR *stream=f.fd<0?nullptr:fdopendir(f.fd);
    if(!stream)return false;
    f.release();
    QByteArray latest;
    timespec time{};
    while(auto e=::readdir(stream)){
        const QByteArray file(e->d_name);
        if(!file.startsWith("bot-")||!file.endsWith(".log"))continue;
        struct stat s{};
        if(::fstatat(dir,file.constData(),&s,AT_SYMLINK_NOFOLLOW)||!regular(s,maxLogBytes))continue;
        if(latest.isEmpty()||s.st_mtim.tv_sec>time.tv_sec ||
           (s.st_mtim.tv_sec==time.tv_sec && s.st_mtim.tv_nsec>time.tv_nsec)){
            time=s.st_mtim;latest=file;
        }
    }
    ::closedir(stream);
    return !latest.isEmpty() && readFile(dir,latest.constData(),tail,maxLogBytes,32768);
}
// The portable profile persists just these two kinds of QSettings INI keys.
// No object deserialization, fallback settings or pathname-based reopen.
bool BotState::load(){
    QByteArray data;
    if(!readFile(dir,"options.ini",data,maxOptions,maxOptions,true))return false;
    QMap<QString,QVariant> parsed;
    QByteArray section;
    for(auto line:data.split('\n')){
        line=line.trimmed();
        if(line.isEmpty()||line.startsWith(';')||line.startsWith('#'))continue;
        if(line=="[General]"||line=="[voiceOptions]"){section=line;continue;}
        auto split=line.indexOf('=');
        if(split<1)return false;
        auto key=line.left(split),v=line.mid(split+1);
        if(section=="[General]"&&key=="uiScale"){
            bool ok=false;int scale=v.toInt(&ok);
            if(!ok)return false;
            parsed["uiScale"]=scale;
        }else if(section=="[voiceOptions]" && key.endsWith("\\push") &&
                 userId(key.left(key.size()-5)) && (v=="true"||v=="false")){
            parsed["voiceOptions/"+QString::fromLatin1(key.left(key.size()-5))+"/push"]=v=="true";
        }else return false;
    }
    values=std::move(parsed);
    return true;
}
bool BotState::writeOptions(){
    if(lock<0)return false;
    QByteArray data;
    if(contains("uiScale"))data="[General]\nuiScale="+QByteArray::number(value("uiScale").toInt())+"\n";
    bool first=true;
    for(auto it=values.cbegin();it!=values.cend();++it){
        if(it.key()=="uiScale")continue;
        const auto id=it.key().section('/',1,1).toLatin1();
        if(!userId(id)||it.key()!="voiceOptions/"+QString::fromLatin1(id)+"/push")return false;
        if(first){data+="\n[voiceOptions]\n";first=false;}
        data+=id+"\\push="+(it.value().toBool()?"true\n":"false\n");
    }
    if(data.size()>maxOptions)return false;
    struct stat old{};
    if(::fstatat(dir,"options.ini",&old,AT_SYMLINK_NOFOLLOW)==0){
        if(!regular(old,maxOptions))return false;
    }else if(errno!=ENOENT)return false;
    auto tmp=".options-"+suffix();
    File f(::openat(dir,tmp.constData(),flags|O_WRONLY|O_CREAT|O_EXCL,0600));
    if(f.fd<0)return false;
    if(!checked(f.fd,0)||::write(f.fd,data.constData(),data.size())!=data.size()||
       ::fsync(f.fd)||::renameat(dir,tmp.constData(),dir,"options.ini")){
        ::unlinkat(dir,tmp.constData(),0);return false;
    }
    return ::fsync(dir)==0;
}
void BotState::setValue(const QString &key,const QVariant &v){
    values.insert(key,v);
    error=writeOptions()?QSettings::NoError:QSettings::AccessError;
}
void BotState::remove(const QString &key){
    values.remove(key);
    error=writeOptions()?QSettings::NoError:QSettings::AccessError;
}
