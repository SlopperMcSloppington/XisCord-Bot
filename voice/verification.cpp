// SPDX-License-Identifier: GPL-3.0-only
#include "voice/controller.hpp"
#include "chat.hpp"

// Never use the audio worker's participant notices to authorize a peer.
// This list comes from the main Gateway. DAVE codes are checked separately.
Array VoiceController::gatewayRoster() const{
    QStringList ids{user};
    const auto group=occupants.constFind(target.guild);
    if(group!=occupants.cend()){
        for(auto i=group->cbegin();i!=group->cend();++i)
            if(i.key()!=user && i->room==target.channel)ids.append(i.key());
    }
    ids.sort();
    return Array::fromStringList(ids);
}
void VoiceController::syncRoster(){
    if(!worker)return;
    const auto current=gatewayRoster();
    if(sentRoster==current)return;
    sentRoster=current;
    clearCheck();
    command({{"roster",current}});
    if(phase==Phase::Active || phase==Phase::Waiting){
        phase=Phase::Waiting;
        if(held){releaseMic();update();}
        speaking.clear();audio();draw();
    }
}
void VoiceController::clearCheck(){
    if(verificationPanel)verificationPanel->close();
    verificationPanel=nullptr;
    challenge.clear();peerToCheck.clear();privacyCode.clear();checkProgress.clear();
    mismatched=false;
}
QString VoiceController::formatPrivacyCode(const QByteArray &digits){
    if(digits.size()!=30||std::any_of(digits.cbegin(),digits.cend(),[](char c){return c<'0'||c>'9';}))return {};
    QString formatted;
    for(int i=0;i<30;i+=5){
        if(i)formatted+=' ';
        formatted+=QString::fromLatin1(digits.mid(i,5));
    }
    return formatted;
}
bool VoiceController::verificationEvent(const QByteArray &line){
    if(!line.startsWith("check ") && !line.startsWith("mismatch "))return false;
    if(!requireCodes || phase!=Phase::Waiting)return true;
    const auto fields=line.split(' ');
    if(fields.first()=="mismatch"){
        if(fields.size()==3 && !challenge.isEmpty() && fields[1]==challenge.toLatin1() &&
           fields[2]==peerToCheck.toLatin1()){
            mismatched=true;
            if(verificationPanel){verificationPanel->close();showVerification();}
        }
        return true;
    }
    if(fields.size()!=6)return true;
    const auto serial=QString::fromLatin1(fields[1]),peer=QString::fromLatin1(fields[2]);
    const int index=fields[3].toInt(),total=fields[4].toInt();
    const auto code=formatPrivacyCode(fields[5]);
    if(!validId(serial)||!validId(peer)||peer==user||index<1||index>total||total>511||
       code.isEmpty())return true;
    if(worker && (!sentRoster.contains(peer) || sentRoster.size()!=total+1))return true;
    const bool next=verificationPanel && challenge==serial;
    clearCheck();
    challenge=serial;peerToCheck=peer;
    checkProgress=QString("Participant %1 of %2").arg(index).arg(total);
    privacyCode=code;
    deadline.stop();
    draw();
    if(next)showVerification();
    return true;
}
void VoiceController::showVerification(){
    if(challenge.isEmpty()||phase!=Phase::Waiting)return;
    if(verificationPanel){verificationPanel->raise();verificationPanel->activateWindow();return;}
    auto panel=new QDialog(chat);verificationPanel=panel;
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle("Verify voice participants");
    panel->setMinimumWidth(415);
    auto layout=box(panel,false,{16,16,16,16},10);
    layout->addWidget(label(checkProgress,"name"));
    auto name=label(members.value(peerToCheck,"Participant").left(50),"name",true);
    name->setTextFormat(Qt::PlainText);
    layout->addWidget(name);
    layout->addWidget(label("Discord ID  "+peerToCheck));
    layout->addWidget(label("Call privacy code  ·  Compare with everyone outside Discord.","hint",true));
    auto code=label(privacyCode,"name");
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(code);
    layout->addWidget(label("Check this person’s identity over a trusted channel outside Discord. "
        "Enter the 45 digits they see for this bot under View Verification Code. "
        "Leave if anyone is unexpected or the call codes differ.",{},true));
    auto input=new QLineEdit;
    input->setObjectName("memberCode");
    input->setPlaceholderText("45-digit member verification code");
    input->setMaxLength(96);
    input->setEchoMode(QLineEdit::Password);
    layout->addWidget(input);
    layout->addWidget(label(mismatched?"Code mismatch. Audio is still off. Check the person and device.":
        push||muted||blocked||deaf?"Audio stays off until everyone is verified. The mic will stay muted.":
        "Your microphone will turn on after the last participant is verified.","hint",true));
    auto actions=box(nullptr,true,{},8);layout->addLayout(actions);
    auto cancel=new QPushButton("Cancel");
    auto submit=new QPushButton("Verify");
    submit->setEnabled(false);submit->setDefault(true);
    actions->addStretch();actions->addWidget(cancel);actions->addWidget(submit);
    auto digits=[input]{return input->text().remove(QRegularExpression("[\\s-]"));};
    connect(input,&QLineEdit::textChanged,panel,[submit,digits]{
        submit->setEnabled(QRegularExpression("^[0-9]{45}$").match(digits()).hasMatch());
    });
    connect(cancel,&QPushButton::clicked,panel,&QDialog::reject);
    connect(submit,&QPushButton::clicked,panel,[this,panel,input,submit,digits,serial=challenge,peer=peerToCheck]{
        if(panel!=verificationPanel||phase!=Phase::Waiting||serial!=challenge||peer!=peerToCheck)return;
        command({{"verify",digits()},{"serial",serial},{"peer",peer}});
        input->clear();input->setEnabled(false);
        submit->setEnabled(false);submit->setText("Checking…");
    });
    connect(panel,&QDialog::finished,this,[this,panel]{if(verificationPanel==panel)verificationPanel=nullptr;});
    panel->open();
}
