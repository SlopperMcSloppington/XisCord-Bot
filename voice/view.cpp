// SPDX-License-Identifier: GPL-3.0-only
#include "voice/controller.hpp"
#include "chat.hpp"
#include "profile.hpp"
#include "diagnostics.hpp"

VoiceController::VoiceController(Chat *view,QBoxLayout *side,QBoxLayout *main,QMenu *options)
    :QObject(view),chat(view),user(id(view->me)),sidebar(side),mainColumn(main){
    toggle=options->addAction("Shared Gateway · Bot");
    toggle->setCheckable(true);toggle->setEnabled(false);
    if(!view->session->demo){
        options->addAction("Voice settings…",this,&VoiceController::showOptions);
        options->addAction("Call diagnostics…",view,[view]{diagnostics::show(view);});
    }
    const auto key="voiceOptions/"+user+"/";
    input=view->preferences.value(key+"input").toString();
    output=view->preferences.value(key+"output").toString();
    push=!view->session->demo && botOptions().value(key+"push",false).toBool();
    requireCodes=!view->session->demo && botOptions().requireVoiceCodes(user);
    joinMuted=view->preferences.value(key+"joinMuted",false).toBool();

    voiceHeader=panel("voiceHeader");
    auto row=box(voiceHeader,true,{7,1,8,1},3);
    button=new QToolButton;
    button->setObjectName("voiceButton");button->setAccessibleName("Toggle voice channels");
    button->setText("VOICE CHANNELS");button->setIcon(symbolIcon("down"));
    button->setIconSize({15,15});button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise(true);button->setCheckable(true);button->setCursor(Qt::PointingHandCursor);
    button->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
    row->addWidget(button);row->addStretch(1);
    auto configure=tool({},"Voice settings",16);configure->setIcon(symbolIcon("tune"));
    configure->setIconSize({17,17});configure->setObjectName("voiceOptions");
    configure->setVisible(!view->session->demo);
    connect(configure,&QToolButton::clicked,this,&VoiceController::showOptions);
    row->addWidget(configure);
    side->addWidget(voiceHeader);
    roomList=new QListWidget;roomList->setObjectName("voiceRooms");
    roomList->setAccessibleName("Voice channels. Select a channel and press Enter to join.");
    initRows();
    side->addWidget(roomList);
    roomHint=label({},"roomHint");roomHint->setContentsMargins(15,2,5,7);
    roomHint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    side->addWidget(roomHint);
    connect(button,&QToolButton::clicked,this,&VoiceController::refreshRooms);

    strip=new QFrame;
    strip->setObjectName("callBar");
    auto body=box(strip,false,{10,6,10,7},2);
    auto top=box(nullptr,true,{},5);body->addLayout(top);
    signalIcon=label();signalIcon->setFixedSize(18,18);top->addWidget(signalIcon);
    auto line=[](const QString &style){
        return singleLine({},style);
    };
    labelTop=line("callTitle");top->addWidget(labelTop,1);
    elapsed=label("00:00","callTime");top->addWidget(elapsed);
    auto action=[](QString name,QString title){
        auto b=new QPushButton;b->setObjectName(name);b->setAutoDefault(false);
        b->setAccessibleName(title);b->setToolTip(title);b->setIconSize({18,18});
        b->setFixedSize(30,28);b->setCursor(Qt::PointingHandCursor);return b;
    };
    hangup=action("end","Disconnect");top->addWidget(hangup);
    auto where=box(nullptr,true,{},4);
    roomLabel=line("roomName");where->addWidget(roomLabel,1);
    quality=label({},"callTime");where->addWidget(quality);body->addLayout(where);
    auto controls=box(nullptr,true,{},4);body->addLayout(controls);
    mic=action("voiceMic","Mute");controls->addWidget(mic);
    deafen=action("voiceDeaf","Deafen");controls->addWidget(deafen);
    labelSub=line("callDetail");controls->addWidget(labelSub,1);
    peopleButton=action("voicePeople","Participants and volumes");
    peopleButton->setIcon(symbolIcon("people"));peopleButton->setFixedWidth(55);
    connect(peopleButton,&QPushButton::clicked,this,&VoiceController::showPeople);
    controls->addWidget(peopleButton);
    again=action("retryVoice","Retry");again->setText("Retry");again->setFixedWidth(52);
    controls->addWidget(again);
    verifyButton=new QPushButton("Verify voice…");
    verifyButton->setObjectName("verifyVoice");
    verifyButton->setAutoDefault(false);
    connect(verifyButton,&QPushButton::clicked,this,&VoiceController::showVerification);
    body->addWidget(verifyButton);
    side->addWidget(strip);
    refreshRooms();
    connect(hangup,&QPushButton::clicked,this,[this]{end();});
    again->setToolTip("Retry with microphone muted");
    connect(again,&QPushButton::clicked,this,[this]{if(phase==Phase::Failed)begin(target,true,deaf);});
    holdPulse.setInterval(200);
    connect(&holdPulse,&QTimer::timeout,this,[this]{
        if(!chat->window()->isActiveWindow()||!chat->isVisible())hold(false);
        else if(held)audio();
    });
    connect(mic,&QPushButton::pressed,this,[this]{if(push)hold(true);});
    connect(mic,&QPushButton::released,this,[this]{hold(false);});
    connect(mic,&QPushButton::clicked,this,[this]{
        if((phase!=Phase::Active&&phase!=Phase::Waiting&&phase!=Phase::Joining)||blocked||deaf||push)return;
        muted=!muted;detail.clear();audio();update();draw();
    });
    connect(deafen,&QPushButton::clicked,this,[this]{
        if(phase!=Phase::Active||serverDeaf)return;
        if(push)releaseMic();
        deaf=!deaf;detail.clear();audio();update();draw();
    });
    auto shortcut=[this](Qt::Key key,std::function<void()> fn){
        auto s=new QShortcut(QKeySequence(Qt::CTRL|Qt::SHIFT|key),chat);
        s->setAutoRepeat(false);
        connect(s,&QShortcut::activated,this,[this,fn]{if(chat->isVisible()&&(phase==Phase::Active||phase==Phase::Waiting||phase==Phase::Joining))fn();});
    };
    shortcut(Qt::Key_M,[this]{if(push)hold(false);else mic->click();});
    shortcut(Qt::Key_D,[this]{deafen->click();});
    for(auto t:{&deadline,&leaveDeadline})t->setSingleShot(true);
    connect(&deadline,&QTimer::timeout,this,&VoiceController::timeout);
    connect(&clock,&QTimer::timeout,this,&VoiceController::tick);
    connect(&leaveDeadline,&QTimer::timeout,this,[this]{
        // Ignore late allocations until a previous leave has been confirmed.
        if(!enabled||awaitingLeave.isEmpty())return;
        diagnostics::event(diagnostics::Event::VoiceLeaveTimeout);
        rejectVoice("Leave not confirmed. Sign out and reconnect before joining again.");
    });
    draw();
}

void VoiceController::draw(){
    const bool active=phase==Phase::Active;
    if(watchingKeys!=(active&&push)){
        watchingKeys=active&&push;
        if(watchingKeys)qApp->installEventFilter(this);
        else qApp->removeEventFilter(this);
    }
    const bool failed=phase==Phase::Failed;
    const bool inCall=active||phase==Phase::Waiting;
    strip->setVisible(phase!=Phase::Idle);
    if(optionsPanel){
        testMic->setEnabled(phase==Phase::Idle||failed);
        refreshVerificationOptions();
    }
    verifyButton->setVisible(phase==Phase::Waiting && !challenge.isEmpty());
    peopleButton->setVisible(inCall);
    quality->setVisible(inCall&&!quality->text().isEmpty());
    if(!inCall&&peoplePanel)peoplePanel->close();
    scheduleRooms();
    if(phase==Phase::Idle)return;
    QString title,sub,colour="#efbf74";
    const bool open=!muted&&!blocked&&!deaf;
    const auto pendingMic=!open?"Mic off":requireCodes?"Mic off until verified":"Mic on when ready";
    switch(phase){
    case Phase::Idle:return;
    case Phase::Joining:title="Connecting…";sub=pendingMic;break;
    case Phase::Waiting:
        title=challenge.isEmpty()?"Securing voice":"Verify participants";
        sub=pendingMic;
        break;
    case Phase::Active:
        title=chat->compactMode?"Connected":"Voice connected";colour="#71e3ad";
        sub=!detail.isEmpty()?detail:deaf?"Deafened":blocked?"Listen only":muted?"Muted":"Mic on";
        if(detail.isEmpty()&&!chat->compactMode)sub+=(requireCodes?"  ·  Verified":"  ·  Encrypted");
        break;
    case Phase::Reconnecting:title="Reconnecting…";sub="Mic off";break;
    case Phase::Failed:title="Voice unavailable";colour="#ff9999";sub=detail;break;
    }
    labelTop->setStyleSheet("color:"+colour+";font-size:13px;font-weight:bold;");
    labelTop->setText(title);labelTop->setToolTip(title);
    signalIcon->setPixmap(symbolIcon("signal",QColor(colour)).pixmap(17,17));
    const QString location=target.name+"  /  "+chat->servers.value(target.guild);
    roomLabel->setText(chat->compactMode?target.name:location);roomLabel->setToolTip(location.toHtmlEscaped());
    labelSub->setText(sub);labelSub->setToolTip(sub.toHtmlEscaped());
    elapsed->setVisible(active && !chat->compactMode);
    if(inCall)refreshPeople();
    again->setVisible(failed&&online&&awaitingLeave.isEmpty()&&!target.channel.isEmpty());
    const bool canMute=active||(!push&&(phase==Phase::Joining||phase==Phase::Waiting));
    mic->setVisible(canMute);deafen->setVisible(active);
    mic->setEnabled(canMute&&!deaf&&!blocked);
    auto titleFor=[](QPushButton *b,const QString &text,const QString &tip){
        b->setAccessibleName(text);b->setToolTip(tip);
    };
    titleFor(mic,push?"Hold F8":open?"Mute":"Unmute",push?"Hold to talk · F8":open?"Mute · Ctrl+Shift+M":"Unmute · Ctrl+Shift+M");
    mic->setIcon(symbolIcon(open?"mic":"mute",open?QColor("#dcfee9"):QColor("#ffa7a9")));
    titleFor(deafen,deaf?"Undeafen":"Deafen",deaf?"Undeafen · Ctrl+Shift+D":"Deafen · Ctrl+Shift+D");
    deafen->setIcon(symbolIcon(deaf?"deaf":"headphones"));deafen->setEnabled(active&&!serverDeaf);
    titleFor(hangup,failed?"Dismiss":"Disconnect",failed?"Dismiss":phase==Phase::Joining?"Cancel":"Leave voice");
    hangup->setIcon(symbolIcon(failed?"close":"leave",Qt::white));
}
