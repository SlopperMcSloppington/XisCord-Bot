// SPDX-License-Identifier: GPL-3.0-only
#include "native/botstore.hpp"
#include <QtCore/qfile.h>
#include <QtCore/qdir.h>
#include <QtCore/qtemporarydir.h>
#include <QtCore/qhash.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>

using namespace botstore;
static int checks=0;
#define CHECK(expr) do { ++checks; if(!(expr)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr);std::abort();} }while(false)
template<typename Fn> void denied(Fn fn){
    try{fn();CHECK(false);}catch(const Error &e){CHECK(!e.message.isEmpty() && !e.message.contains("synthetic"));}
}
static QByteArray read(const QString &path){
    QFile file(path);CHECK(file.open(QIODevice::ReadOnly));return file.readAll();
}
static void write(const QString &path,const QByteArray &data){
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly|QIODevice::Truncate));CHECK(f.write(data)==data.size());
}
static int mode(const QString &path){
    struct stat st{};CHECK(lstat(QFile::encodeName(path).constData(),&st)==0);return st.st_mode&0777;
}
int main(int argc,char **argv){
    umask(0077);
    QTemporaryDir home;CHECK(home.isValid());
    const auto path=home.path()+"/bots";
    const QByteArray raw="synthetic.test.credential",pass="synthetic passphrase for testing";
    const auto file=path+"/77.xcb",other=path+"/81.xcb";
    if(argc==2 && QByteArray(argv[1])=="--isolated-keyring"){
        // Run only with a newly created throwaway HOME and Secret Service.
        CHECK(qEnvironmentVariable("XC_ISOLATED_KEYRING")=="yes");
        try{
            Store real(path);
            CHECK(real.save("77",raw,Mode::Keyring,{}).isEmpty());
            CHECK(!read(file).contains(raw));
            CHECK(Store(path).unlock("77",Mode::Keyring,{})==raw);
            CHECK(real.save("77","synthetic.rotated",Mode::Keyring,{}).isEmpty());
            CHECK(real.unlock("77",Mode::Keyring,{})=="synthetic.rotated");
            const auto saved=read(file);
            CHECK(real.forget("77").isEmpty());CHECK(!QFileInfo::exists(file));
            write(file,saved);denied([&]{real.unlock("77",Mode::Keyring,{});});
            std::puts("PASS  Isolated Secret Service save, unlock, rotate and remove");
            return 0;
        }catch(const Error &e){std::fprintf(stderr,"%s\n",qPrintable(e.message));return 1;}
    }
    QHash<QByteArray,QByteArray> keys;bool locked=false;
    Keyring service=[&](Action action,const QByteArray &slot,const QByteArray &key){
        CHECK(!key.contains(raw) && !slot.contains(raw));
        if(locked)throw Error{"Locked"};
        if(action==Action::Store){CHECK(key.size()==32);keys[slot]=key;}
        else if(action==Action::Forget)CHECK(keys.remove(slot)==1);
        return keys.value(slot);
    };
    Store store(path,service);
    CHECK(store.entries().isEmpty() && !QFileInfo::exists(path));
    denied([&]{store.save("../77",raw,Mode::Passphrase,pass);});
    denied([&]{store.save("77","Bearer invalid",Mode::Passphrase,pass);});
    denied([&]{store.save("77",raw,Mode::Passphrase,"too short");});
    CHECK(store.save("77",raw,Mode::Passphrase,pass).isEmpty());
    CHECK(mode(path)==0700 && mode(file)==0600 && keys.isEmpty());
    const auto initial=read(file);
    CHECK(!initial.contains(raw) && !initial.contains(pass));
    CHECK(Store(path).unlock("77",Mode::Passphrase,pass)==raw);
    denied([&]{store.unlock("77",Mode::Passphrase,"another passphrase");});
    denied([&]{store.unlock("77",Mode::Keyring,{});});
    auto broken=initial;broken[broken.size()-1]=char(broken.back()^1);write(file,broken);
    denied([&]{store.unlock("77",Mode::Passphrase,pass);});
    write(other,initial);
    denied([&]{store.unlock("81",Mode::Passphrase,pass);});
    write(file,initial);
    locked=true;denied([&]{store.save("77",raw,Mode::Keyring,{});});
    CHECK(read(file)==initial && keys.isEmpty());
    locked=false;
    CHECK(store.save("77",raw,Mode::Passphrase,pass).isEmpty() && initial!=read(file));
    CHECK(store.save("81",raw,Mode::Keyring,{}).isEmpty());
    CHECK(keys.size()==1 && store.entries().size()==2 && !read(other).contains(raw) && !read(other).contains(keys.constBegin().value()));
    locked=true;denied([&]{store.unlock("81",Mode::Keyring,{});});
    locked=false;
    CHECK(store.unlock("81",Mode::Keyring,{})==raw);
    CHECK(store.save("81","synthetic.rotated",Mode::Keyring,{}).isEmpty() && keys.size()==1);
    CHECK(store.unlock("81",Mode::Keyring,{})=="synthetic.rotated");
    CHECK(store.forget("81").isEmpty() && keys.isEmpty() && !QFileInfo::exists(other));
    CHECK(store.unlock("77",Mode::Passphrase,pass)==raw);
    CHECK(QFile::link(file,other));
    denied([&]{store.unlock("81",Mode::Passphrase,pass);});
    denied([&]{store.save("81",raw,Mode::Keyring,{});});
    denied([&]{store.forget("81");});
    CHECK(QFile::remove(other));
    CHECK(::chmod(QFile::encodeName(file).constData(),0644)==0);
    denied([&]{store.unlock("77",Mode::Passphrase,pass);});
    CHECK(::chmod(QFile::encodeName(file).constData(),0600)==0);
    write(file,"truncated");
    denied([&]{store.unlock("77",Mode::Passphrase,pass);});
    CHECK(store.forget("77").isEmpty() && store.entries().isEmpty());
    CHECK(QDir(path).isEmpty());
    CHECK(::chmod(QFile::encodeName(path).constData(),0755)==0);
    denied([&]{store.save("77",raw,Mode::Keyring,{});});
    std::printf("PASS  %d encrypted bot storage checks\n",checks);
}
