// SPDX-License-Identifier: GPL-3.0-only
#include "window.hpp"
#include "profile.hpp"
#include "voice/controller.hpp"
#include <ctime>

void Chat::setupSystem(QMenu *menu,QMenu *alerts) {
    alerts->addAction("This conversation…",this,&Chat::channelAlerts);
    auto sounds=alerts->addMenu("Notification sound file");
    sounds->addAction("Choose audio file…",this,[this]{
        auto path=QFileDialog::getOpenFileName(this,"Notification sound",{},"Audio (*.mp3 *.ogg *.wav *.flac)");
        if(!path.isEmpty()) {
            if(!QFileInfo(path).isFile() || QFileInfo(path).size()>10*1024*1024) {status("Choose a local sound under 10 MiB.");return;}
            preferences.setValue("soundFile",path);status("Notification sound saved.");
        }
    });
    sounds->addAction("Restore bundled sound",this,[this]{preferences.remove("soundFile");status("Original sound restored.");});
    auto options=menu->addMenu("System and performance");
    options->addAction("Resource monitor…",this,&Chat::monitorPanel);
}
void Chat::updateConnection() {
    const bool preview=bool(session->demo);
    auto ms=session->latencyMs;
    auto state=preview?QString("Offline preview"):session->authPaused()?QString(session->loginChanged()?"Login changed":"Login paused (401)"):(!networkOk?QString("Reconnecting…"):
        QString(live?"Live":"Connected")+(ms>=0?QString(" · %1 ms").arg(ms):""));
    if(connection->toolTip()!=state) {
        connection->setPixmap(dot(preview || session->authPaused() || !networkOk?"offline":"online").pixmap(18));
        connection->setToolTip(state);
        metrics->setText(state);metrics->setToolTip("Last successful API read · round trip");
        metrics->setVisible(!compactMode);
    }
}
void Chat::monitorPanel() {
    auto d=new QDialog(this);
    d->setWindowTitle("Resource monitor");d->setObjectName("monitor");d->setAttribute(Qt::WA_DeleteOnClose);
    d->setFixedWidth(365);
    auto layout=box(d,false,{20,18,20,18},10);
    auto readout=label({},"name");
    auto bar=new QProgressBar;
    layout->addWidget(readout);layout->addWidget(bar);
    auto detail=label({},"hint",true);
    layout->addWidget(detail);
    layout->addWidget(label("Memory and the preview threshold include voice. CPU covers the main app. FFplay runs separately.","hint",true));
    auto close=new QPushButton("Close");layout->addWidget(close);
    connect(close,&QPushButton::clicked,d,&QDialog::accept);
    auto timer=new QTimer(d);
    auto update=[=,prev=std::clock(),wall=QDateTime::currentMSecsSinceEpoch()]() mutable {
        auto now=std::clock();
        auto epochMs=QDateTime::currentMSecsSinceEpoch();
        auto cpu=epochMs-wall>100?QString::number((now-prev)*1.e5/CLOCKS_PER_SEC/(epochMs-wall),'f',1)+"%":"sampling…";
        prev=now;wall=epochMs;
        int rss=rssKiB();
        int voiceRss=voice?voice->workerKiB():0;
        readout->setText(QString("%1 MiB RSS     ·     CPU %2").arg((rss+voiceRss)/1024.,0,'f',1).arg(cpu));
        bar->setRange(0,media->budget*1024);
        bar->setValue(qMin(rss+voiceRss,bar->maximum()));
        bar->setFormat(voiceRss?QString("Voice %1 MiB  ·  Previews %2 MiB").arg(voiceRss/1024.,0,'f',1).arg(media->budget)
            :QString("%1 MiB threshold").arg(media->budget));
        detail->setText(QString("%1 messages · %2 active rows\n%3 cached chats · %4 pending requests\n%5\n%6")
            .arg(rows.size()).arg(rendered.size()).arg(pages.size()).arg(jobs.size()).arg(connection->toolTip())
            .arg(media->conserving?"Previews paused":lowMemory?"Low-memory mode":"Normal memory use"));
    };
    update();
    connect(timer,&QTimer::timeout,d,update);timer->start(1500);
    d->show();
}
