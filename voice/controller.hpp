// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "client.hpp"
#include "voice/devices.hpp"
#include <QtWidgets/qslider.h>
class Chat;
class VoiceController;
class VoiceLink:public QObject{
public:
    using QObject::QObject;
    virtual bool updateVoiceState(const Obj &data)=0;
};
VoiceLink *openVoiceLink(Chat *chat,VoiceController *controller);
class VoiceController final:public QObject{
public:
    VoiceController(Chat *view,QBoxLayout *side,QBoxLayout *main,QMenu *settings);
    void fitSidebar();
    void snapshot(const Obj &guild,bool replay=false);
    ~VoiceController() override;
    void startShared();
    void catalogue(QString guild,const Array &data);
    void selected();
    void dispatch(QString kind,const Obj &event,bool replay=false);
    // Returns true only for recoverable losses that may schedule a retry.
    bool gatewayLost(int code=0,bool rejected=false);
    bool isEnabled() const {return enabled;}
    void rejectVoice(QString reason);
    void shutDown();
    void minimise();
    int workerKiB() const;
private:
    friend struct VoiceCheck;
    enum class Phase {Idle, Joining, Waiting, Active, Reconnecting, Failed};
    struct Target {
        QString guild,channel,name;
        int position=0,limit=0;
    };
    Chat *chat;
    const QString user;
    VoiceLink *link=nullptr;
    QToolButton *button=nullptr;
    QAction *toggle=nullptr;
    QWidget *strip=nullptr;
    QLabel *labelTop=nullptr,*labelSub=nullptr,*elapsed=nullptr;
    QPushButton *mic=nullptr,*deafen=nullptr,*hangup=nullptr,*again=nullptr;
    struct Occupant {
        QString room,name,photo,serverPhoto;
        bool muted=false;
        void update(const QString &guild,const QString &uid,const Obj &profile);
    };
    QString participantPhoto(const QString &uid) const;
    QHash<QString,QHash<QString,Occupant>> occupants;
    int occupantCount=0;
    QBoxLayout *sidebar=nullptr,*mainColumn=nullptr;
    QWidget *voiceHeader=nullptr;
    QListWidget *roomList=nullptr;
    QLabel *roomHint=nullptr,*roomLabel=nullptr,*signalIcon=nullptr;
    QTimer redrawRooms;
    Target nextRoom;
    bool quietSwitch=false,deafSwitch=false;
    void initRows();
    void refreshRooms();
    void scheduleRooms();
    void rememberState(const QString &guild,const Obj &e);
    void chooseRoom(QListWidgetItem *row);
    void finishSwitch();
    void sortRooms();
    QVector<Target> rooms;
    QString roomsGuild,sessionId,endpoint,ticket,detail,awaitingLeave;
    QByteArray allocationId;
    QProcess *worker=nullptr;
    QTimer deadline,clock,leaveDeadline;
    QElapsedTimer duration;
    Target target;
    Phase phase=Phase::Idle;
    quint64 generation=0;
    quint64 securityGeneration=0;
    bool refused=false,enabled=false,online=false,muted=true,deaf=false,blocked=false,serverDeaf=false;
    bool requested=false,wasActive=false,joinedRoom=false;
    int reconnects=0;
    qint64 lastBoot=0;
    QTimer holdPulse,levelTimer;
    bool joinMuted=false,push=false,held=false,testing=false,watchingKeys=false;
    int meterTicks=0;
    QString input,output;
    AudioRoutes routes;
    QObject *watch=nullptr;
    QProcess *meter=nullptr;
    QPointer<QDialog> optionsPanel,peoplePanel,verificationPanel;
    QPushButton *verifyButton=nullptr;
    QString challenge,peerToCheck,privacyCode,checkProgress;
    bool mismatched=false,requireCodes=false;
    QCheckBox *codesBox=nullptr;
    QLabel *codesHint=nullptr,*callCode=nullptr;
    QPushButton *checkNow=nullptr;
    void refreshVerificationOptions();
    Array sentRoster;
    Array gatewayRoster() const;
    void syncRoster();
    void clearCheck();
    void showVerification();
    bool verificationEvent(const QByteArray &line);
    static QString formatPrivacyCode(const QByteArray &digits);
    QComboBox *inputBox=nullptr,*outputBox=nullptr;
    QCheckBox *pushBox=nullptr;
    QProgressBar *level=nullptr;
    QPushButton *testMic=nullptr,*peopleButton=nullptr;
    QLabel *deviceHint=nullptr,*quality=nullptr,*gainText=nullptr;
    QListWidget *people=nullptr;
    QSlider *gain=nullptr;
    QHash<QString,QString> members;
    QSet<QString> speaking,quiet;
    // Rebuilt by the matching roster refresh. Store indexes, never item pointers.
    QHash<QString,int> sidebarPeers,peopleRows;
    QHash<QString,int> volumes;
    bool eventFilter(QObject *object,QEvent *event) override;
    void hold(bool on);
    void releaseMic();
    void showOptions();
    void watchRoutes();
    void refreshRoutes(AudioRoutes next);
    void fillDevices();
    void applyRoutes(bool unplugged);
    void testInput();
    void stopTest();
    void showPeople();
    void refreshPeople();
    void refreshPeopleButton();
    void paintPerson(QListWidgetItem *row,const QString &uid);
    void updateSpeaker(const QString &uid);
    void selectPerson();
    bool member(QString uid,QString name={});
    void removeMember(QString uid);
    void resetPeople();
    bool handleActivity(const QByteArray &line);
    void command(const Obj &data);
    void setEnabled(bool enable);
    void begin(Target t,bool keepMuted=false,bool keepDeaf=false);
    void join(bool manual,bool keepMuted=false);
    void launch();
    void receiveWorker(QByteArray line);
    void end(QString reason={});
    void stopWorker();
    void timeout();
    void networkDrop();
    void clearAllocation();
    bool update(bool leave=false);
    QByteArray audioMode() const;
    void audio();
    void draw();
    void tick();
    QString workerPath() const;
};
