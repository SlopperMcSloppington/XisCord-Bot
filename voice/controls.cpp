// SPDX-License-Identifier: GPL-3.0-only
#include "voice/controller.hpp"
#include "chat.hpp"
#include "profile.hpp"

void VoiceController::command(const Obj &data){
    if(worker)worker->write(QJsonDocument(data).toJson(QJsonDocument::Compact)+'\n');
}
void VoiceController::releaseMic(){
    holdPulse.stop();held=false;muted=true;
    speaking.remove(user);
}
void VoiceController::hold(bool on){
    if(on==held)return;
    if(on){
        if(!push||blocked||deaf||phase!=Phase::Active||!chat->isVisible()||!chat->window()->isActiveWindow())return;
        held=true;muted=false;detail.clear();holdPulse.start();
    }else releaseMic();
    audio();update();draw();
}
bool VoiceController::eventFilter(QObject *o,QEvent *e){
    if(held&&(e->type()==QEvent::ApplicationDeactivate||
       ((e->type()==QEvent::WindowDeactivate||e->type()==QEvent::Hide)&&o==chat->window())))hold(false);
    if(push&&phase==Phase::Active&&(e->type()==QEvent::KeyPress||e->type()==QEvent::KeyRelease)){
        auto k=static_cast<QKeyEvent*>(e);
        if(k->key()==Qt::Key_F8){
            const bool down=e->type()==QEvent::KeyPress;
            if(down&&(k->modifiers()!=Qt::NoModifier||!chat->window()->isActiveWindow()))return false;
            if(!down&&!held)return false;
            if(!k->isAutoRepeat())hold(down);
            return true;
        }
    }
    return false;
}
void VoiceController::watchRoutes(){
    if(!optionsPanel&&(phase==Phase::Idle||phase==Phase::Failed)){
        delete watch;watch=nullptr;routes={};return;
    }
    if(!watch)watch=watchAudio(this,[this](AudioRoutes r){refreshRoutes(std::move(r));});
}
void VoiceController::refreshRoutes(AudioRoutes next){
    if(routes.connected==next.connected&&routes.sources==next.sources&&routes.sinks==next.sinks&&
       routes.source==next.source&&routes.sink==next.sink)return;
    bool lostInput=routes.connected&&routes.route(true,input)!=next.route(true,input);
    bool lostOutput=routes.connected&&routes.route(false,output)!=next.route(false,output);
    const bool disconnected=routes.connected&&!next.connected;
    if(next.connected){
        if(!input.isEmpty()&&next.route(true,input).isEmpty()){input.clear();lostInput=true;}
        if(!output.isEmpty()&&next.route(false,output).isEmpty()){output.clear();lostOutput=true;}
    }
    routes=std::move(next);
    if(lostInput||lostOutput||disconnected)applyRoutes(lostOutput||disconnected);
    fillDevices();
}
void VoiceController::fillDevices(){
    if(!optionsPanel)return;
    auto fill=[](QComboBox *list,const QVector<AudioPort> &items,const QString &selected,const QString &current){
        QSignalBlocker block(list);
        list->clear();
        list->addItem("System default",QString());
        for(const auto &item:items){
            const auto title=(item.title.isEmpty()?item.id:item.title).simplified().left(80);
            list->addItem(title,item.id);
            if(item.id==current)list->setItemText(0,"System default · "+title);
        }
        if(!selected.isEmpty()&&list->findData(selected)<0)list->addItem("Unavailable · "+selected.left(40),selected);
        list->setCurrentIndex(qMax(0,list->findData(selected)));
    };
    fill(inputBox,routes.sources,input,routes.source);
    fill(outputBox,routes.sinks,output,routes.sink);
    if(!testing)deviceHint->setText(routes.connected?"Test locally for 10 seconds outside a call. Only the level is displayed.":
        "Waiting for PulseAudio or PipeWire…");
}
void VoiceController::applyRoutes(bool unplugged){
    stopTest();
    {
        const auto key="voiceOptions/"+user+"/";
        chat->preferences.setValue(key+"input",input);
        chat->preferences.setValue(key+"output",output);
    }
    if(phase==Phase::Active||phase==Phase::Waiting||phase==Phase::Joining||phase==Phase::Reconnecting){
        releaseMic();
        if(unplugged)deaf=true;
        detail=deaf?"Output changed · Deafened":"Device changed · Muted";
        audio();command({{"input",input},{"output",output}});
        if(requested)update();
        draw();
    }
}
void VoiceController::refreshVerificationOptions(){
    if(!optionsPanel||!codesBox)return;
    const bool disconnected=phase==Phase::Idle||phase==Phase::Failed;
    codesBox->setEnabled(disconnected);
    const bool pending=phase==Phase::Waiting && requireCodes && !challenge.isEmpty();
    checkNow->setVisible(pending);
    if(disconnected){
        codesHint->setText(requireCodes?
            "Audio waits until you confirm every participant’s code. Changes to the group require a fresh check.":
            "Audio starts automatically after encryption and roster checks. Participant identities are supplied by Discord.");
    }else if(pending){
        codesHint->setText("Audio is paused. Check the participants before continuing.");
    }else if(phase==Phase::Active){
        codesHint->setText(requireCodes?
            "Participant codes verified. Disconnect to change this setting.":
            "Encrypted. You can compare the call privacy code outside Discord. Disconnect to change this setting.");
    }else{
        codesHint->setText("Waiting for encrypted voice. Disconnect to change this setting.");
    }
    const bool haveCode=phase==Phase::Active && !privacyCode.isEmpty();
    callCode->setText(haveCode?privacyCode:QString());
    callCode->setVisible(haveCode);
}
void VoiceController::showOptions(){
    if(optionsPanel){optionsPanel->raise();optionsPanel->activateWindow();return;}
    auto panel=new QDialog(chat);optionsPanel=panel;
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle("Voice settings");
    panel->resize(398,480);
    auto layout=box(panel,false,{18,16,18,16},9);
    auto device=[&](const QString &caption){
        layout->addWidget(label(caption,"name"));
        auto list=new QComboBox;
        list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        list->setMinimumContentsLength(25);
        layout->addWidget(list);return list;
    };
    inputBox=device("Microphone");
    outputBox=device("Audio output");
    auto choose=[this]{
        input=inputBox->currentData().toString();output=outputBox->currentData().toString();
        applyRoutes(false);
    };
    for(auto list:{inputBox,outputBox})connect(list,QOverload<int>::of(&QComboBox::activated),panel,choose);
    auto row=box(nullptr,true,{},10);layout->addLayout(row);
    testMic=new QPushButton("Test mic");testMic->setAutoDefault(false);row->addWidget(testMic);
    level=new QProgressBar;level->setRange(0,100);level->setValue(0);level->setFormat("%p%");
    row->addWidget(level,1);
    deviceHint=label({},"hint",true);layout->addWidget(deviceHint);
    testMic->setEnabled(phase==Phase::Idle||phase==Phase::Failed);
    connect(testMic,&QPushButton::clicked,panel,[this]{if(testing)stopTest();else testInput();});
    pushBox=new QCheckBox("Push to talk · Hold F8");pushBox->setChecked(push);layout->addWidget(pushBox);
    auto joinBox=new QCheckBox("Join muted for this session");
    joinBox->setObjectName("voiceJoinMuted");
    joinBox->setChecked(joinMuted);joinBox->setEnabled(!push);
    layout->addWidget(joinBox);
    connect(joinBox,&QCheckBox::toggled,panel,[this](bool value){
        joinMuted=value;
        chat->preferences.setValue("voiceOptions/"+user+"/joinMuted",value);
    });
    connect(pushBox,&QCheckBox::toggled,joinBox,&QCheckBox::setDisabled);
    connect(pushBox,&QCheckBox::toggled,panel,[this](bool value){
        push=value;releaseMic();audio();if(requested)update();draw();
        auto &saved=botOptions();
        saved.setValue("voiceOptions/"+user+"/push",push);
        if(saved.status()!=QSettings::NoError)
            QMessageBox::warning(optionsPanel,"Push to talk","Could not save this setting. Check the microphone mode after restarting.");
    });
    layout->addWidget(label("Voice privacy","name"));
    codesBox=new QCheckBox("Require participant codes before audio");
    codesBox->setObjectName("requireVoiceCodes");
    codesBox->setChecked(requireCodes);
    layout->addWidget(codesBox);
    codesHint=label({},"hint",true);layout->addWidget(codesHint);
    callCode=label({},"name");callCode->setObjectName("callPrivacyCode");
    callCode->setAccessibleName("Call privacy code");
    callCode->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    layout->addWidget(callCode);
    checkNow=new QPushButton("Verify voice…");layout->addWidget(checkNow);
    connect(checkNow,&QPushButton::clicked,this,&VoiceController::showVerification);
    connect(codesBox,&QCheckBox::clicked,panel,[this](bool value){
        if(phase!=Phase::Idle&&phase!=Phase::Failed){
            codesBox->setChecked(requireCodes);return;
        }
        if(botOptions().setVoiceCodes(user,value)){
            requireCodes=value;
            refreshVerificationOptions();
        }else{
            // If storage is inaccessible, err on the side of requiring codes.
            requireCodes=botOptions().requireVoiceCodes(user)||value;
            codesBox->setChecked(requireCodes);
            refreshVerificationOptions();
            QMessageBox::warning(optionsPanel,"Voice privacy","Could not save this setting. Check the private state folder and confirm your selection before the next call.");
        }
    });
    refreshVerificationOptions();
    layout->addWidget(label("With XisCord focused, use Ctrl+Shift+M to mute and Ctrl+Shift+D to deafen. Changing devices mutes the mic.","hint",true));
    auto done=new QPushButton("Done");layout->addWidget(done);
    connect(done,&QPushButton::clicked,panel,&QDialog::accept);
    connect(panel,&QDialog::finished,this,[this]{
        stopTest();optionsPanel=nullptr;codesBox=nullptr;watchRoutes();
    });
    watchRoutes();fillDevices();panel->show();
}
void VoiceController::testInput(){
    if(chat->session->demo||!optionsPanel||testing||(phase!=Phase::Idle&&phase!=Phase::Failed))return;
    if(rssKiB()>195*1024){deviceHint->setText("Memory is low. Close heavy media first.");return;}
    testing=true;meterTicks=0;testMic->setText("Stop test");
    deviceHint->setText("Listening locally · No audio is sent or saved");
    connect(&levelTimer,&QTimer::timeout,this,[this]{
        if(!optionsPanel||!optionsPanel->isVisible()||optionsPanel->isMinimized()||++meterTicks>=100){stopTest();return;}
        if(meterTicks%10==0){
            chat->media->voiceKiB=workerKiB();
            chat->media->checkPressure();
            if(chat->media->combinedKiB()*1024LL>238000000)stopTest();
        }
    });
    levelTimer.start(100);
    const auto program=workerPath();
    if(program.isEmpty()){stopTest();deviceHint->setText("Audio worker not installed.");return;}
    auto p=meter=new QProcess(this);
    p->setStandardErrorFile(QProcess::nullDevice());
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p]{
        while(p==meter&&p->canReadLine()){
            const auto line=p->readLine(64).trimmed();
            if(line.startsWith("level "))level->setValue(qBound(0,line.mid(6).toInt(),100));
        }
    });
    connect(p,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),this,[this,p](int code,QProcess::ExitStatus){
        if(meter!=p)return;
        stopTest();if(code&&optionsPanel)deviceHint->setText("Microphone unavailable. Check the selected device.");
    });
    connect(p,&QProcess::errorOccurred,this,[this,p](QProcess::ProcessError err){
        if(p==meter&&err==QProcess::FailedToStart){stopTest();if(optionsPanel)deviceHint->setText("Cannot start the audio worker.");}
    });
    p->start(program,{"--mic-test"});
    if(p==meter){
        p->write(QJsonDocument(Obj{{"input",input}}).toJson(QJsonDocument::Compact)+'\n');
        p->closeWriteChannel();
    }
}
void VoiceController::stopTest(){
    if(!testing)return;
    testing=false;levelTimer.stop();levelTimer.disconnect(this);
    if(auto p=std::exchange(meter,nullptr)){
        p->disconnect(this);
        if(p->state()!=QProcess::NotRunning){p->kill();p->waitForFinished(250);}
        p->deleteLater();
    }
    chat->media->voiceKiB=0;
    if(optionsPanel){level->setValue(0);testMic->setText("Test mic");fillDevices();}
}

bool VoiceController::member(QString uid,QString name){
    if(!validId(uid))return false;
    if(name.isEmpty()){
        auto group=occupants.constFind(target.guild);
        if(group!=occupants.cend()){
            auto person=group->constFind(uid);
            if(person!=group->cend() && person->room==target.channel)name=person->name;
        }
    }
    if(members.contains(uid)&&name.isEmpty())return false;
    if(members.size()>=512&&!members.contains(uid))return false;
    if(uid==user)name="You";
    else if(name.isEmpty()){
        for(const auto &row:std::as_const(chat->rows)){
            auto author=row["author"].toObject();
            if(id(author)==uid){name=display(author);break;}
        }
    }
    name=name.simplified().left(64);
    if(name.isEmpty())name="User "+uid;
    if(members.value(uid)==name)return false;
    members.insert(uid,name);
    if(volumes.contains(uid))command({{"user",uid},{"volume",volumes[uid]}});
    return true;
}
void VoiceController::removeMember(QString uid){
    if(!members.remove(uid))return;
    speaking.remove(uid);quiet.remove(uid);refreshPeople();
}
void VoiceController::resetPeople(){
    members.clear();speaking.clear();quiet.clear();
    quality->clear();quality->hide();refreshPeople();
}
bool VoiceController::handleActivity(const QByteArray &line){
    if(line.startsWith("ping ")){
        bool ok=false;int ms=line.mid(5).toInt(&ok);
        if(ok&&ms>=0&&ms<=120000){
            quality->setText(QString::number(ms)+" ms");
            quality->setStyleSheet(QString("color: %1;").arg(ms<100?"#76dcaa":ms<200?"#f6c866":"#ff8894"));
            quality->setToolTip("Voice gateway round trip");
            quality->setVisible(phase==Phase::Active||phase==Phase::Waiting);
        }
    }else if(line.startsWith("join ")){
        if(member(QString::fromLatin1(line.mid(5))))refreshPeople();
    }
    else if(line.startsWith("left "))removeMember(QString::fromLatin1(line.mid(5)));
    else if(line=="speaking"||line.startsWith("speaking ")){
        QSet<QString> next;
        bool joined=false;
        if(phase==Phase::Active&&!deaf)for(const auto &raw:line.mid(9).split(' ')){
            auto uid=QString::fromLatin1(raw);
            if(!validId(uid)||(uid==user&&(blocked||muted)))continue;
            if(!members.contains(uid) && member(uid))joined=true;
            if(members.contains(uid))next.insert(uid);
        }
        if(!joined && next==speaking)return true;
        speaking.swap(next);
        if(joined)refreshPeople();
        else {
            if(next.size()!=speaking.size())refreshPeopleButton();
            for(const auto &uid:std::as_const(next))if(!speaking.contains(uid))updateSpeaker(uid);
            for(const auto &uid:std::as_const(speaking))if(!next.contains(uid))updateSpeaker(uid);
        }
    }else return false;
    return true;
}
void VoiceController::refreshPeopleButton(){
    const bool live=!speaking.isEmpty();
    peopleButton->setText(QString::number(members.size()));
    peopleButton->setAccessibleName(QString("Participants, %1 speaking out of %2").arg(speaking.size()).arg(members.size()));
    const QString style=live?"color:#79e4b0;":"";
    if(peopleButton->styleSheet()!=style)peopleButton->setStyleSheet(style);
    peopleButton->setToolTip(live?"Speaking / in call · Adjust volumes":"Participants and individual volumes");
}
void VoiceController::paintPerson(QListWidgetItem *row,const QString &uid){
    const bool talking=speaking.contains(uid);
    const bool silent=uid==user?(muted||deaf||blocked):quiet.contains(uid);
    row->setText((talking?"●  ":"    ")+members.value(uid)+(talking?"  ·  Speaking":silent?"  ·  Muted":""));
    row->setForeground(talking?QColor("#79e4b0"):QColor("#e2e7ef"));
}
void VoiceController::refreshPeople(){
    if(deaf)speaking.clear();
    if(muted||blocked)speaking.remove(user);
    scheduleRooms();
    refreshPeopleButton();
    if(!peoplePanel)return;
    // Update in place while speakers change, preserving selection and scroll.
    QSignalBlocker block(people);
    for(int i=people->count()-1;i>=0;--i)
        if(!members.contains(people->item(i)->data(Qt::UserRole).toString()))delete people->takeItem(i);
    peopleRows.clear();
    peopleRows.reserve(members.size());
    for(int i=0;i<people->count();++i){
        auto row=people->item(i);peopleRows.insert(row->data(Qt::UserRole).toString(),i);
    }
    for(auto it=members.cbegin();it!=members.cend();++it){
        const auto uid=it.key();
        auto row=people->item(peopleRows.value(uid,-1));
        if(!row){
            peopleRows.insert(uid,people->count());
            row=new QListWidgetItem(people);row->setData(Qt::UserRole,uid);
            row->setToolTip(uid);row->setSizeHint(QSize(0,30));
        }
        chat->media->listAvatar(row,uid,it.value(),participantPhoto(uid));
        paintPerson(row,uid);
        if(uid!=user&&(!people->currentItem()||people->currentItem()->data(Qt::UserRole).toString()==user))
            people->setCurrentItem(row);
    }
    selectPerson();
}
void VoiceController::selectPerson(){
    auto row=people->currentItem();
    const auto uid=row?row->data(Qt::UserRole).toString():QString();
    const bool other=members.contains(uid)&&uid!=user;
    QSignalBlocker block(gain);
    gain->setEnabled(other);
    gain->setValue(volumes.value(uid,100));
    gainText->setText(other?QString("Playback volume  ·  %1%").arg(gain->value()):"Select another person to adjust volume");
}
void VoiceController::showPeople(){
    if(phase!=Phase::Waiting&&phase!=Phase::Active)return;
    if(peoplePanel){peoplePanel->raise();peoplePanel->activateWindow();return;}
    auto panel=new QDialog(chat);peoplePanel=panel;
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle("In this call");panel->resize(330,300);
    auto layout=box(panel,false,{14,14,14,14},9);
    people=new QListWidget;people->setIconSize({20,20});people->setUniformItemSizes(true);layout->addWidget(people,1);
    gainText=label({},"name");layout->addWidget(gainText);
    auto line=box(nullptr,true,{},8);layout->addLayout(line);
    gain=new QSlider(Qt::Horizontal);gain->setRange(0,200);gain->setSingleStep(5);
    line->addWidget(gain,1);
    auto reset=new QPushButton("Reset");line->addWidget(reset);
    connect(reset,&QPushButton::clicked,panel,[this]{gain->setValue(100);});
    connect(people,&QListWidget::currentRowChanged,panel,[this]{selectPerson();});
    connect(gain,&QSlider::valueChanged,panel,[this](int n){
        auto row=people->currentItem();if(!row)return;
        const auto uid=row->data(Qt::UserRole).toString();
        if(uid==user||!members.contains(uid))return;
        if(n==100)volumes.remove(uid);
        else if(volumes.size()<512||volumes.contains(uid))volumes.insert(uid,n);
        else {selectPerson();return;}
        command({{"user",uid},{"volume",n}});
        gainText->setText(QString("Playback volume  ·  %1%").arg(n));
    });
    layout->addWidget(label("0% mutes this person for you. Changes last for this call.","hint",true));
    connect(panel,&QDialog::finished,this,[this]{peoplePanel=nullptr;peopleRows.clear();});
    refreshPeople();panel->show();
}
