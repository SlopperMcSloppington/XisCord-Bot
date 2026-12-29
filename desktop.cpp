// SPDX-License-Identifier: GPL-3.0-only
#include "desktop.hpp"
Desktop::Desktop(QWidget *window):owner(window) {
    tray.setContextMenu(&menu);
    menu.addAction("Show XisCord",this,&Desktop::restore);
    menu.addSeparator();
    popups=toggle("desktop","Desktop notifications");
    audio=toggle("sound","Notification sound");
    every=toggle("all","All server messages",false);
    minimise=toggle("minimise","Minimise to tray");
    menu.addSeparator();
    menu.addAction("Quit XisCord",this,[this]{if(owner->close()) qApp->quit();});
    connect(&tray,&QSystemTrayIcon::activated,this,[this](auto reason){
        if(reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick) restore();
    });
    connect(&tray,&QSystemTrayIcon::messageClicked,this,[this]{activate(trayServer,trayChannel);});
    sound.setStandardInputFile(QProcess::nullDevice());
    sound.setStandardOutputFile(QProcess::nullDevice());
    sound.setStandardErrorFile(QProcess::nullDevice());
    soundLimit.setSingleShot(true);
    connect(&soundLimit,&QTimer::timeout,this,[this]{retryWithFfplay=false;sound.kill();});
    connect(&sound,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,
            [this](int code,QProcess::ExitStatus status){soundFinished(code!=0 || status!=QProcess::NormalExit);});
    connect(&sound,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart)soundFinished(true);
    });
    connect(audio,&QAction::toggled,this,[this](bool on){if(!on)stopSound();});
    bool present=tray.isSystemTrayAvailable();
    minimise->setEnabled(present);
    badge(0);
    if(present) tray.show();
    connect(&fallback,&QTimer::timeout,this,[this]{
        if(!tray.isSystemTrayAvailable() || !minimise->isChecked()) restore();
    });
    connect(minimise,&QAction::toggled,this,[this](bool on){if(!on && fallback.isActive()) restore();});
}
Desktop::~Desktop() {
    tray.hide();
    tray.setContextMenu(nullptr);
    notices.insert(&sound);
    for(auto p:notices) {
        p->disconnect(this);
        if(p->state()!=QProcess::NotRunning) {p->kill();p->waitForFinished(500);}
    }
}
QAction *Desktop::toggle(QString key,QString text,bool def) {
    auto a=menu.addAction(text);
    a->setCheckable(true);
    a->setChecked(settings.value(key,def).toBool());
    connect(a,&QAction::toggled,this,[this,key](bool on){settings.setValue(key,on);});
    return a;
}
void Desktop::restore() {
    fallback.stop();
    if(owner->isMaximized()) owner->showMaximized();
    else owner->showNormal();
    owner->raise();
    owner->activateWindow();
}
void Desktop::minimiseWindow() {
    if(owner->isMinimized() && tray.isSystemTrayAvailable() && minimise->isChecked()) {
        tray.show(); owner->hide(); fallback.start(3000);
    }
}
void Desktop::badge(quint64 n) {
    if(n && count) {
        count=n;
        tray.setToolTip(QString("XisCord · %1 unread").arg(n));
        return;
    }
    count=n;
    auto icon=owner->windowIcon();
    if(n) {
        auto pm=icon.pixmap(64);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::white);
        p.setBrush(QColor("#ed4245"));
        p.drawEllipse(39,1,23,23);
        p.end();
        icon=QIcon(pm);
    }
    tray.setIcon(icon);
    tray.setToolTip(n?QString("XisCord · %1 unread").arg(n):"XisCord");
}
void Desktop::activate(QString sid,QString cid) {
    restore();
    if(navigate && validId(cid)) navigate(sid,cid);
}
void Desktop::trayAlert(QString body,QString sid,QString cid) {
    if(!tray.isVisible()) return;
    trayServer=sid;trayChannel=cid;
    tray.showMessage("XisCord",body,QSystemTrayIcon::NoIcon,5000);
}
void Desktop::stopSound() {
    queued=Cue::None;
    retryWithFfplay=false;
    if(sound.state()!=QProcess::NotRunning)sound.kill();
}
void Desktop::soundFinished(bool failed) {
    soundLimit.stop();
    const auto previous=std::exchange(playing,Cue::None);
    const bool retry=std::exchange(retryWithFfplay,false);
    if(failed && retry && audio->isChecked()){
        play(previous,false,true);
        if(playing!=Cue::None)return;
    }
    if(queued!=Cue::None)play(std::exchange(queued,Cue::None));
}
void Desktop::play(Cue cue,bool test,bool ffOnly) {
    if(!audio->isChecked() || cue==Cue::None)return;
    if(playing!=Cue::None){
        // Keep one player. A quick Leave supersedes Join immediately.
        // A message during a room cue can wait, but never queue a backlog.
        if(cue!=Cue::Message){
            queued=cue;
            retryWithFfplay=false;
            sound.kill();
        }else if(playing!=Cue::Message && queued==Cue::None)queued=cue;
        return;
    }
    QString path;
    if(cue==Cue::Message)path=settings.value("soundFile").toString();
    const bool bundled=path.isEmpty() || !QFileInfo(path).isAbsolute() || !QFileInfo(path).isFile();
    if(bundled){
        const auto name=cue==Cue::Join?"login.wav":cue==Cue::Leave?"logout.wav":"receive.wav";
        path=rootPath()+"/sounds/pidgin/"+name;
    }
    QString program;
    QStringList args;
    // paplay reads the short PCM files directly. Keep the existing players
    // for custom files and for desktops without a PulseAudio service.
    if(bundled && !ffOnly){
        program=QStandardPaths::findExecutable("paplay");
        args=QStringList{path};
    }else if(!ffOnly && path.endsWith(".mp3",Qt::CaseInsensitive)){
        program=QStandardPaths::findExecutable("mpg123");
        args=QStringList{"-q",path};
    }
    retryWithFfplay=!program.isEmpty();
    if(program.isEmpty()){
        program=QStandardPaths::findExecutable("ffplay");
        args=QStringList{"-nodisp","-autoexit","-loglevel","quiet","-protocol_whitelist","file","-t","8","-i",path};
    }
    if(program.isEmpty() || !QFileInfo(path).isFile()){
        if(test)QApplication::beep();
        return;
    }
    playing=cue;
    soundLimit.start(10000);
    sound.start(program,args);
}
void Desktop::alert(QString body,bool test,QString sid,QString cid) {
    if(!test && last.isValid() && last.elapsed()<2000) return;
    last.start();
    play(Cue::Message,test);
    if(!popups->isChecked()) return;
    auto notify=QStandardPaths::findExecutable("notify-send");
    if(notify.isEmpty() || notices.size()>=3) {trayAlert(body,sid,cid);return;}
    auto notice=new QProcess(this);
    notices.insert(notice);
    notice->setStandardErrorFile(QProcess::nullDevice());
    auto finish=[this,notice,sid,cid,body](int code){
        if(!notices.remove(notice)) return;
        auto answer=notice->readAllStandardOutput().trimmed();
        notice->deleteLater();
        if(code) trayAlert(body,sid,cid);
        else if(answer=="default") activate(sid,cid);
    };
    connect(notice,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[finish](int code){finish(code);});
    connect(notice,&QProcess::errorOccurred,this,[finish](QProcess::ProcessError err){if(err==QProcess::FailedToStart) finish(-1);});
    notice->start(notify,{"-a","XisCord","-i","xiscord","-t","6000","-h","boolean:suppress-sound:true",
                          "--action=default=Open conversation","XisCord",body});
    QTimer::singleShot(10000,notice,[notice]{if(notice->state()!=QProcess::NotRunning) notice->kill();});
}
