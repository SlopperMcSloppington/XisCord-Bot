// SPDX-License-Identifier: GPL-3.0-only
#include "botstore.hpp"
#include <QtCore/qdir.h>
#include <QtCore/qfile.h>
#include <QtCore/qregularexpression.h>
#include <QtCore/qstandardpaths.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <cerrno>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace botstore {
void wipe(QByteArray &b){
    if(!b.isEmpty() && b.isDetached())OPENSSL_cleanse(b.data(),size_t(b.size()));
    b.clear();
}
namespace {
constexpr int saltBytes=16,nonceBytes=12,tagBytes=16,headerBytes=5+saltBytes+nonceBytes;
constexpr int maxRecord=headerBytes+2048+tagBytes;
constexpr auto io="Cannot access private bot storage. Check the data directory and file permissions.";
constexpr auto invalid="The passphrase or key is wrong, or the saved token is damaged.";
constexpr auto crypto="Could not protect this token. No new token was saved.";
constexpr auto keyWarning="An old key may remain in your desktop keyring. Remove its XisCord Bot entry there.";
void require(bool ok,const char *message=io){if(!ok)throw Error{QString::fromUtf8(message)};}
struct Clear {QByteArray &b; ~Clear(){wipe(b);}};
struct Fd {
    int fd;
    explicit Fd(int n):fd(n){}
    ~Fd(){if(fd!=-1)::close(fd);}
    Fd(const Fd&)=delete;
};
bool valid(const QString &id){
    static const QRegularExpression digits(R"(\A[1-9][0-9]{0,19}\z)");
    return digits.match(id).hasMatch();
}
bool tokenFormat(const QByteArray &raw){
    if(raw.isEmpty() || raw.size()>2048)return false;
    for(unsigned char c:raw)
        if(!((c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') ||
             c=='-' || c=='_' || c=='.' || c=='~' || c=='+' || c=='/' || c=='='))return false;
    return true;
}
QByteArray filename(const QString &id){
    require(valid(id));
    return id.toLatin1()+".xcb";
}
QByteArray randomBytes(int count){
    QByteArray b(count,Qt::Uninitialized);
    require(RAND_bytes(reinterpret_cast<unsigned char*>(b.data()),count)==1,crypto);
    return b;
}
int directory(const QString &path,bool create){
    require(!path.isEmpty() && QDir::isAbsolutePath(path));
    const auto name=QFile::encodeName(path);
    if(create){
        require(QDir().mkpath(QFileInfo(path).absolutePath()));
        require(::mkdir(name.constData(),0700)==0 || errno==EEXIST);
    }
    Fd f(::open(name.constData(),O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if(!create && f.fd<0 && errno==ENOENT)return -1;
    struct stat st{};
    require(f.fd>=0 && ::fstat(f.fd,&st)==0 && S_ISDIR(st.st_mode) &&
            st.st_uid==geteuid() && !(st.st_mode&0077));
    int result=f.fd;f.fd=-1;
    return result;
}
QByteArray readFile(int dir,const QByteArray &name,bool optional=false){
    Fd f(::openat(dir,name.constData(),O_NOFOLLOW|O_RDONLY|O_CLOEXEC|O_NONBLOCK));
    if(optional && f.fd<0 && errno==ENOENT)return {};
    struct stat st{};
    require(f.fd>=0 && ::fstat(f.fd,&st)==0 && S_ISREG(st.st_mode) &&
            st.st_uid==geteuid() && !(st.st_mode&0077) && st.st_nlink==1 && st.st_size<=maxRecord);
    QByteArray data(int(st.st_size),Qt::Uninitialized);
    for(int pos=0;pos<data.size();){
        auto n=::read(f.fd,data.data()+pos,size_t(data.size()-pos));
        if(n<0 && errno==EINTR)continue;
        require(n>0);pos+=int(n);
    }
    return data;
}
// The temporary file always contains ciphertext. Replacement occurs only once
// the entire record has been written, so an earlier saved login survives errors.
void commit(int dir,const QByteArray &name,const QByteArray &data){
    auto tmp=".new-"+randomBytes(16).toHex();
    Fd f(::openat(dir,tmp.constData(),O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600));
    require(f.fd>=0);
    try{
        for(int pos=0;pos<data.size();){
            auto n=::write(f.fd,data.constData()+pos,size_t(data.size()-pos));
            if(n<0 && errno==EINTR)continue;
            require(n>0);pos+=int(n);
        }
        require(::fsync(f.fd)==0);
        require(::renameat(dir,tmp.constData(),dir,name.constData())==0);
        ::fsync(dir);
    }catch(...){::unlinkat(dir,tmp.constData(),0);throw;}
}
Mode modeOf(const QByteArray &record){
    if(record.size()<=headerBytes+tagBytes || !record.startsWith("XCB2"))return Mode::Unknown;
    auto mode=Mode(record.at(4));
    return mode==Mode::Passphrase || mode==Mode::Keyring?mode:Mode::Unknown;
}
QByteArray slot(const QString &id,const QByteArray &data){
    return id.toLatin1()+"-"+data.mid(5,saltBytes).toHex();
}
const unsigned char *bytes(const QByteArray &b){return reinterpret_cast<const unsigned char*>(b.constData());}
QByteArray derive(const QByteArray &pass,const QByteArray &header){
    require(!pass.isEmpty() && pass.size()<=4096,invalid);
    QByteArray key(32,Qt::Uninitialized);
    // Fixed cost per format version. Untrusted record bytes cannot set the work factor.
    if(EVP_PBE_scrypt(pass.constData(),size_t(pass.size()),bytes(header)+5,saltBytes,
                      65536,8,2,96ULL*1024*1024,reinterpret_cast<unsigned char*>(key.data()),32)!=1){
        wipe(key);throw Error{"Could not unlock private storage. Check available memory."};
    }
    return key;
}
// Record = XCB2 | mode | random salt/key handle | nonce | ciphertext | tag.
// Authenticate the bot ID as well as the header to bind each file to its account.
QByteArray crypt(bool encrypt,const QByteArray &key,const QString &id,const QByteArray &header,
                 const QByteArray &input,QByteArray &tag){
    require(header.size()==headerBytes && key.size()==32 && tag.size()==tagBytes,invalid);
    using Context=std::unique_ptr<EVP_CIPHER_CTX,decltype(&EVP_CIPHER_CTX_free)>;
    Context ctx(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);
    const auto aad=header+id.toLatin1();
    int len=0,tail=0;
    require(ctx && EVP_CipherInit_ex(ctx.get(),EVP_aes_256_gcm(),nullptr,bytes(key),
                                   bytes(header)+5+saltBytes,encrypt?1:0)==1,crypto);
    require(EVP_CipherUpdate(ctx.get(),nullptr,&len,bytes(aad),aad.size())==1,crypto);
    if(!encrypt)require(EVP_CIPHER_CTX_ctrl(ctx.get(),EVP_CTRL_GCM_SET_TAG,tagBytes,tag.data())==1,invalid);
    QByteArray output(input.size()+EVP_MAX_BLOCK_LENGTH,Qt::Uninitialized);
    auto ptr=reinterpret_cast<unsigned char*>(output.data());
    if(EVP_CipherUpdate(ctx.get(),ptr,&len,bytes(input),input.size())!=1 ||
       EVP_CipherFinal_ex(ctx.get(),ptr+len,&tail)!=1 || len+tail!=input.size()){
        wipe(output);throw Error{encrypt?crypto:invalid};
    }
    output.resize(len+tail);
    if(encrypt)require(EVP_CIPHER_CTX_ctrl(ctx.get(),EVP_CTRL_GCM_GET_TAG,tagBytes,tag.data())==1,crypto);
    return output;
}
QString discardKey(const Keyring &service,const QString &id,const QByteArray &old){
    if(modeOf(old)!=Mode::Keyring)return {};
    try{service(Action::Forget,slot(id,old),{});return {};}
    catch(...){return keyWarning;}
}
}
Store::Store(QString location,Keyring service):folder(std::move(location)),keyring(std::move(service)){
    if(folder.isEmpty()){
        const auto base=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        if(!base.isEmpty())folder=base+"/xiscord-bot";
    }
}
QVector<Entry> Store::entries() const {
    QVector<Entry> result;
    Fd dir(directory(folder,false));
    if(dir.fd<0)return result;
    for(const auto &name:QDir(folder).entryList({"*.xcb"},QDir::Files|QDir::NoSymLinks,QDir::Time)){
        const auto id=name.left(name.size()-4);
        if(!valid(id))continue;
        try{result.append({id,modeOf(readFile(dir.fd,filename(id)))});}
        catch(const Error &){continue;}
    }
    return result;
}
QString Store::save(const QString &id,const QByteArray &raw,Mode mode,const QByteArray &pass) const {
    const auto name=filename(id);
    require(tokenFormat(raw),crypto);
    require(mode==Mode::Keyring || mode==Mode::Passphrase,crypto);
    if(mode==Mode::Passphrase)require(pass.size()>=12,"Use at least 12 characters for the passphrase.");
    Fd dir(directory(folder,true));
    const auto previous=readFile(dir.fd,name,true);
    const auto header=QByteArray("XCB2")+char(mode)+randomBytes(saltBytes+nonceBytes);
    QByteArray key=mode==Mode::Keyring?randomBytes(32):derive(pass,header);
    Clear cleanup{key};
    QByteArray tag(tagBytes,Qt::Uninitialized);
    auto body=crypt(true,key,id,header,raw,tag);
    if(mode==Mode::Keyring)keyring(Action::Store,slot(id,header),key);
    try{commit(dir.fd,name,header+body+tag);}
    catch(...){
        if(mode==Mode::Keyring)try{keyring(Action::Forget,slot(id,header),{});}catch(...){}
        throw;
    }
    return discardKey(keyring,id,previous);
}
QByteArray Store::unlock(const QString &id,Mode expected,const QByteArray &pass) const {
    const auto name=filename(id);
    Fd dir(directory(folder,false));
    require(dir.fd>=0);
    const auto data=readFile(dir.fd,name);
    require(expected!=Mode::Unknown && modeOf(data)==expected,invalid);
    const auto header=data.left(headerBytes);
    auto key=expected==Mode::Keyring?keyring(Action::Load,slot(id,data),{}):derive(pass,header);
    Clear cleanup{key};
    auto tag=data.right(tagBytes);
    auto token=crypt(false,key,id,header,data.mid(headerBytes,data.size()-headerBytes-tagBytes),tag);
    if(!tokenFormat(token)){wipe(token);throw Error{invalid};}
    return token;
}
QString Store::forget(const QString &id) const {
    const auto name=filename(id);
    Fd dir(directory(folder,false));
    require(dir.fd>=0);
    const auto previous=readFile(dir.fd,name);
    require(::unlinkat(dir.fd,name.constData(),0)==0);
    ::fsync(dir.fd);
    return discardKey(keyring,id,previous);
}
}
