// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "widgets.hpp"
class Desktop final : public QObject {
    friend struct VoiceCheck;
    enum class Cue {None, Message, Join, Leave};
    QWidget *owner;
    QSettings settings{"XisCord","XisCord"};
    QSystemTrayIcon tray;
    QMenu menu;
    QProcess sound;
    QTimer soundLimit;
    Cue playing=Cue::None, queued=Cue::None;
    bool retryWithFfplay=false;
    void play(Cue cue,bool test=false,bool ffOnly=false);
    void soundFinished(bool failed);
    void stopSound();
    QSet<QProcess*> notices;
    QString trayServer,trayChannel;
    void trayAlert(QString body,QString sid,QString cid);
    QElapsedTimer last;
    QTimer fallback;
    QAction *toggle(QString key,QString text,bool def=true);
public:
    QAction *popups,*audio,*every,*minimise;
    quint64 count=0;
    explicit Desktop(QWidget *owner);
    ~Desktop() override;
    void restore();
    void minimiseWindow();
    void badge(quint64 n);
    void alert(QString body="Test notification",bool test=false,QString sid={},QString cid={});
    void voiceSound(bool joined) {play(joined?Cue::Join:Cue::Leave);}
    void activate(QString sid,QString cid);
    std::function<void(QString,QString)> navigate;
};
