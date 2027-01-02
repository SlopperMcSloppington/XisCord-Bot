// SPDX-License-Identifier: GPL-3.0-only
// Separate portable target. No CLI login or host override.
#include "window.hpp"
#include "profile.hpp"
#include "version.hpp"
#include "diagnostics.hpp"
#include <QtNetwork/qsslsocket.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#ifndef XC_SOUP
#error "The bot target requires libsoup 3"
#endif
#undef signals
#include <gio/gio.h>

namespace {
int fail(const char *message){
    std::fprintf(stderr,"XisCord — %s\n",message);
    return 1;
}
int showLog(){
    BotState state(botStateDirectory(),false);
    QByteArray tail;
    if(!state.latestLog(tail))return fail("No readable private diagnostic log.");
    QQueue<QByteArray> lines;
    auto parts=tail.split('\n');
    parts.removeLast();
    for(auto line:parts){
        if(!line.startsWith("XC-DIAG +")||line.size()>255)continue;
        if(std::any_of(line.cbegin(),line.cend(),[](unsigned char c){return c<32||c>126;}))continue;
        lines.enqueue(line+'\n');
        if(lines.size()>100)lines.dequeue();
    }
    for(const auto &line:lines)std::fwrite(line.constData(),1,size_t(line.size()),stdout);
    return 0;
}
int checkRuntime(){
    QDir dir(QCoreApplication::applicationDirPath());
    if(!dir.exists("theme.qss") || !dir.exists("assets/settings.png") || !dir.exists("xiscord.svg") || !dir.exists("demo.json"))
        return fail("Missing application files. Extract the entire archive into a new folder.");
    QFileInfo worker(dir.filePath("xiscord-bot-audio"));
    if(!worker.isFile() || !worker.isExecutable() || worker.isSymLink())
        return fail("Missing bot audio worker. Keep both executables together.");
    QProcess check;
    check.start(worker.absoluteFilePath(),QStringList{"--check"});
    if(!check.waitForFinished(4000) || check.exitStatus()!=QProcess::NormalExit ||
       check.exitCode()!=0 || check.readAllStandardOutput().trimmed()!="xiscord-3-guild-audio-v4")
        return fail("Cannot run the bot audio worker. Extract XisCord 3 into a fresh folder and check Opus, libpulseaudio and OpenSSL 3.");
    if(!QSslSocket::supportsSsl())return fail("Qt 5 TLS unavailable. Check qt5-network and OpenSSL.");
    if(!g_tls_backend_supports_tls(g_tls_backend_get_default()))
        return fail("Gateway TLS unavailable. Check glib-networking.");
    return 0;
}
}
int main(int argc,char **argv){
    ::umask(0077);
    ::prctl(PR_SET_DUMPABLE,0,0,0,0);
    bool compact=false;
    for(int i=1;i<argc;++i){
        const auto arg=QByteArray(argv[i]);
        if(argc==2 && arg=="--version"){
            std::printf("XisCord %s (bot only, x86_64 glibc)\n",xiscordVersion);return 0;
        }
        if(argc==2 && (arg=="--check" || arg=="--log")){
            QCoreApplication app(argc,argv);
            if(arg=="--log")return showLog();
            if(checkRuntime())return 1;
            std::puts("PASS  Qt TLS, Gateway TLS, bot audio worker, voice address checks and assets. No login or network request.");
            return 0;
        }
        if(arg=="--compact")compact=true;
        else if(arg!="--diagnostics"){
            std::fputs("Usage: ./start-bot [--compact] | --check | --log | --version\n",stderr);
            return 2;
        }
    }
    if(!geteuid())return fail("Start as a desktop user without sudo.");
    auto &state=botOptions();
    if(!state.valid())return fail("Unsafe state folder. Use a private directory without symlinks or shared writable parents.");
    if(!state.acquire())return fail("Another bot session is open or the private lock or settings file is unsafe.");
    QTemporaryDir profile(QDir::tempPath()+"/xiscord-bot-XXXXXX");
    if(!profile.isValid())return fail("Cannot create a temporary profile.");
    profileName="xiscord-bot";
    temporaryProfile=profile.path();
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,temporaryProfile);
    QSettings::setPath(QSettings::NativeFormat,QSettings::SystemScope,temporaryProfile+"/system");
    if(!QSettings("XisCord","XisCord").fileName().startsWith(temporaryProfile+"/"))
        return fail("Cannot isolate settings.");
    QString name;
    auto closeLog=[](FILE *f){std::fclose(f);};
    std::unique_ptr<FILE,decltype(closeLog)> output(state.newLog(name),closeLog);
    if(!output)return fail("Cannot create a private diagnostic log.");
    std::fprintf(stderr,"Local diagnostics: %s/%s\n",qPrintable(botStateDirectory()),qPrintable(name));
    diagnostics::start(stdout,output.get(),true);
    diagnostics::event(diagnostics::Event::SharedGateway);
    applyInterfaceScale();
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc,argv);
    if(checkRuntime())return 1;
    configure(app);
    app.setApplicationName("XisCord");
    app.setApplicationVersion(xiscordVersion);
    app.setDesktopFileName("xiscord-bot");
    if(compact)app.setProperty("compactOverride",true);
    int result;
    {
        Window window;
        window.show();
        result=app.exec();
    }
    QThreadPool::globalInstance()->waitForDone();
    diagnostics::start(nullptr);
    return result;
}
