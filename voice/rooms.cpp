// SPDX-License-Identifier: GPL-3.0-only
#include "voice/controller.hpp"
#include "chat.hpp"
#include <QtWidgets/qstyleditemdelegate.h>
#include <algorithm>

namespace {
enum { Room=Qt::UserRole, Guild, Person, Badge, Current, Talking, Silent, RoomAction };
// A room is an explicit action. Keyboard navigation on its own must never
// connect the microphone or change the current text channel.
class VoiceRow final:public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p,const QStyleOptionViewItem &o,const QModelIndex &m)const override{
        const auto title=m.data().toString(),uid=m.data(Person).toString();
        const auto tag=m.data(Badge).toString();
        const bool live=m.data(Current).toBool(),talking=m.data(Talking).toBool();
        const bool over=(o.state&QStyle::State_MouseOver) || (o.state&QStyle::State_HasFocus);
        const bool disabled=!(o.state&QStyle::State_Enabled);
        p->save();p->setRenderHint(QPainter::Antialiasing);
        QRect rect=o.rect.adjusted(3,1,-3,-1);
        if(over || (uid.isEmpty()&&live)){
            p->setPen(Qt::NoPen);
            p->setBrush(live && uid.isEmpty()?QColor(67,173,136,39):QColor(157,171,195,31));
            p->drawRoundedRect(rect,6,6);
        }
        auto c=disabled?QColor("#979eab"):talking||live?QColor("#82e4b7"):
               over?QColor("#fafbff"):QColor("#c6cbd6");
        if(!uid.isEmpty()&&!talking)c=QColor("#c9ced9");
        auto font=o.font;const bool small=rect.height()<28;
        font.setPixelSize(uid.isEmpty()?(small?13:14):12);font.setBold(live&&uid.isEmpty());
        p->setFont(font);
        int left=rect.left()+9,right=rect.right()-9,y=rect.center().y()+1;
        if(uid.isEmpty()){
            symbolIcon("speaker",c).paint(p,QRect(left,y-10,20,20));left+=28;
        }else{
            left+=18;
            m.data(Qt::DecorationRole).value<QIcon>().paint(p,QRect(left,y-10,20,20));
            if(talking){
                p->setPen(QPen(c,1.6));p->setBrush(Qt::NoBrush);p->drawEllipse(QPoint(left+10,y),11,11);
            }
            left+=27;
            if(m.data(Silent).toBool()){
                symbolIcon("mute").paint(p,QRect(right-15,y-8,16,16));right-=21;
            }
        }
        const auto action=m.data(RoomAction).toString();
        if(!action.isEmpty()){
            const auto ink=action=="joinVoice"?QColor("#82e4b7"):QColor("#b6c3ff");
            symbolIcon(action,over?QColor(Qt::white):ink).paint(p,QRect(right-17,y-9,18,18));
            right-=23;
        }else if(!tag.isEmpty()){
            auto f=font;f.setPixelSize(11);f.setBold(false);p->setFont(f);
            int width=QFontMetrics(f).horizontalAdvance(tag)+12;
            QRect b(right-width,y-9,width,18);
            p->setPen(Qt::NoPen);p->setBrush(live?QColor(70,190,140,37):QColor(154,164,193,32));
            p->drawRoundedRect(b,5,5);
            p->setPen(live?c:QColor("#cbd1e2"));p->drawText(b,Qt::AlignCenter,tag);
            right-=width+7;p->setFont(font);
        }
        p->setPen(c);
        const int available=qMax(0,right-left);
        p->drawText(QRect(left,rect.top(),available,rect.height()),Qt::AlignLeft|Qt::AlignVCenter,
                    QFontMetrics(font).elidedText(title,Qt::ElideRight,available));
        p->restore();
    }
};
}
void VoiceController::initRows(){
    roomList->setItemDelegate(new VoiceRow(roomList));
    roomList->setSelectionMode(QAbstractItemView::NoSelection);
    roomList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    roomList->setVerticalScrollMode(QListWidget::ScrollPerPixel);
    roomList->setMouseTracking(true);
    roomList->setCursor(Qt::PointingHandCursor);
    connect(roomList,&QListWidget::itemClicked,this,&VoiceController::chooseRoom);
    connect(roomList,&QListWidget::itemActivated,this,&VoiceController::chooseRoom);
    redrawRooms.setSingleShot(true);redrawRooms.setInterval(12);
    connect(&redrawRooms,&QTimer::timeout,this,&VoiceController::refreshRooms);
}

void VoiceController::sortRooms(){
    std::stable_sort(rooms.begin(),rooms.end(),[](const Target &a,const Target &b){
        return a.position<b.position;
    });
    scheduleRooms();
}
void VoiceController::catalogue(QString guild,const Array &items){
    if(roomsGuild!=guild)nextRoom={};
    roomsGuild=guild;rooms.clear();
    if(validId(guild)){
        QSet<QString> seen;
        for(const auto &row:items){
            const auto c=row.toObject();
            if(rooms.size()>=256)break;
            if(c["type"].toInt(-1)!=2 || !validId(id(c)) || seen.contains(id(c)) ||
               (c.contains("guild_id")&&c["guild_id"].toString()!=guild))continue;
            seen.insert(id(c));
            rooms.append({guild,id(c),titleOf(c).simplified().left(80),c["position"].toInt(),
                          qBound(0,c["user_limit"].toInt(),9999)});
        }
    }
    sortRooms();refreshRooms();
}
void VoiceController::selected(){
    if(peoplePanel)refreshPeople();
    scheduleRooms();
}
void VoiceController::Occupant::update(const QString &guild,const QString &uid,const Obj &profile){
    const auto account=profile["user"].toObject();
    if(account.contains("id") && id(account)!=uid)return;
    if(profile.contains("nick") || name.isEmpty()){
        auto label=profile["nick"].toString().simplified();
        if(label.isEmpty() && (account.contains("username") || account.contains("global_name")))
            label=display(account).simplified();
        if(!label.isEmpty())name=label.left(64);
    }
    // Voice updates can contain only mute flags. Keep existing photos until
    // an explicit change, including a null server override, arrives.
    if(id(account)==uid && account.contains("avatar"))photo=Media::userPhoto(account);
    if(profile.contains("avatar"))serverPhoto=Media::guildPhoto(guild,uid,profile["avatar"].toString());
}
QString VoiceController::participantPhoto(const QString &uid) const {
    if(uid.isEmpty())return {};
    const auto group=occupants.constFind(target.guild);
    if(group!=occupants.cend()){
        const auto person=group->constFind(uid);
        if(person!=group->cend() && person->room==target.channel){
            if(!person->serverPhoto.isEmpty())return person->serverPhoto;
            if(!person->photo.isEmpty())return person->photo;
        }
    }
    if(uid==user)return Media::userPhoto(chat->me);
    // The audio worker can report an ID before the associated voice state.
    if(chat->server==target.guild){
        for(auto it=chat->rows.crbegin();it!=chat->rows.crend();++it){
            const auto author=it->value("author").toObject();
            if(id(author)==uid)return Media::userPhoto(author);
        }
    }
    return {};
}
void VoiceController::rememberState(const QString &guild,const Obj &e){
    const auto uid=e["user_id"].toString(),cid=e["channel_id"].toString();
    if(!validId(guild)||!validId(uid)||(!validId(cid)&&!e["channel_id"].isNull()))return;
    if(!occupants.contains(guild)&&(cid.isEmpty()||occupants.size()>=200))return;
    auto &group=occupants[guild];
    if(cid.isEmpty()){
        occupantCount-=group.remove(uid);
    }else{
        if(!group.contains(uid)){
            if(occupantCount>=8192 || group.size()>=512)return;
            ++occupantCount;
        }
        auto &person=group[uid];
        person.room=cid;
        person.muted=e["mute"].toBool()||e["self_mute"].toBool()||e["suppress"].toBool();
        person.update(guild,uid,e["member"].toObject());
    }
    if(guild==roomsGuild)scheduleRooms();
}
void VoiceController::snapshot(const Obj &guild,bool replay){
    const auto gid=id(guild);
    if(!enabled||(!online&&!replay)||!validId(gid)||!guild["voice_states"].isArray())return;
    occupantCount-=occupants.take(gid).size();
    for(const auto &v:guild["voice_states"].toArray())rememberState(gid,v.toObject());
    // The initial snapshot often separates partial voice states from member
    // records. Retain only the bounded set of participants already in voice.
    auto group=occupants.find(gid);
    if(group!=occupants.end())for(const auto &entry:guild["members"].toArray()){
        const auto profile=entry.toObject();
        const auto uid=id(profile["user"].toObject());
        auto person=group->find(uid);
        if(person!=group->end())person->update(gid,uid,profile);
    }
    if(gid==target.guild)syncRoster();
    if(gid==target.guild && peoplePanel)refreshPeople();
    if(gid==roomsGuild)scheduleRooms();
}
void VoiceController::scheduleRooms(){
    if(roomList&&!redrawRooms.isActive())redrawRooms.start();
}
void VoiceController::refreshRooms(){
    redrawRooms.stop();
    sidebarPeers.clear();
    const auto saved=roomList->verticalScrollBar()->value();
    const bool preview=bool(chat->session->demo),compact=chat->compactMode;
    const bool folded=button->isChecked();
    const bool canJoin=enabled && online && !refused && awaitingLeave.isEmpty() &&
        !chat->session->authPaused() && phase!=Phase::Reconnecting;
    roomList->setEnabled(canJoin && !preview);
    button->setEnabled(!refused);
    button->setIcon(symbolIcon(folded?"right":"down"));
    button->setText(compact?"VOICE":"VOICE CHANNELS");
    button->setToolTip(folded?"Show voice channels":"Hide voice channels");
    roomHint->setText(!awaitingLeave.isEmpty()?"Leaving channel…":
        refused?"Voice unavailable":preview?"Offline preview · Voice disabled":
        !online?"Connecting to Gateway…":rooms.isEmpty()?"No voice channels":"");
    const bool guild=roomsGuild!="dm";
    voiceHeader->setVisible(guild);
    roomHint->setVisible(guild && !folded && !roomHint->text().isEmpty());
    roomList->setVisible(guild && !folded && !rooms.isEmpty());
    QHash<QString,int> inRoom;
    const auto group=occupants.constFind(roomsGuild);
    if(group!=occupants.cend())for(const auto &person:group.value())++inRoom[person.room];
    int n=0,height=0,highlight=-1;
    const auto current=roomList->currentItem();
    const QString currentId=current?current->data(Room).toString():QString();
    const QString currentPeer=current?current->data(Person).toString():QString();
    QSignalBlocker block(roomList);
    for(const auto &r:std::as_const(rooms)){
        const bool active=r.guild==target.guild && r.channel==target.channel &&
            phase!=Phase::Idle && phase!=Phase::Failed;
        auto row=roomList->item(n);
        if(!row)row=new QListWidgetItem(roomList);
        const int count=active?members.size():inRoom.value(r.channel);
        auto tag=r.limit?QString("%1 / %2").arg(count).arg(r.limit):count?QString::number(count):QString();
        if(active)tag=phase==Phase::Joining?"…":QString::number(count);
        // Keep occupancy and capacity visible. Empty rooms have space for an action.
        const bool moving=phase!=Phase::Idle && phase!=Phase::Failed;
        const bool available=canJoin && !preview && (!moving || requested);
        const bool willMute=joinMuted || (moving && (muted || blocked || deaf));
        const QString action=available && !active && tag.isEmpty()
            ? (moving?"moveVoice":"joinVoice") : QString();
        const auto tip=preview?"Voice is unavailable offline":active?"View participants and adjust volume":
            !available?"Voice unavailable":
            (QString(moving?"Move to ":"Join ")+r.name+(push?" · Hold F8 to talk":willMute?" · Muted":" · Mic on when ready"));
        auto set=[&](QListWidgetItem *item,QString name,QString uid,QString badge,bool silent,int h){
            if(uid==currentPeer && r.channel==currentId)highlight=n;
            ++n;height+=h;
            item->setText(name);item->setData(Room,r.channel);item->setData(Guild,r.guild);
            item->setData(Person,uid);item->setData(Badge,badge);item->setData(Current,active);
            item->setData(Silent,silent);item->setData(Talking,!uid.isEmpty()&&speaking.contains(uid));
            chat->media->listAvatar(item,uid,name,participantPhoto(uid));
            item->setData(RoomAction,uid.isEmpty()?action:QString());
            item->setData(Qt::AccessibleTextRole,uid.isEmpty()?(available&&!active?tip:name+" · "+tip):name);
            item->setToolTip(tip.toHtmlEscaped());item->setSizeHint({0,h});
        };
        set(row,r.name,{},tag,false,compact?27:35);
        if(active && (phase==Phase::Waiting||phase==Phase::Active)){
            auto ids=members.keys();
            const int shown=qMin(6,ids.size());
            std::partial_sort(ids.begin(),ids.begin()+shown,ids.end(),[&](const QString &a,const QString &b){
                if((a==user)!=(b==user))return a==user;
                const int order=members.value(a).compare(members.value(b),Qt::CaseInsensitive);
                return order?order<0:a<b;
            });
            for(int i=0;i<shown;++i){
                const auto &uid=ids.at(i);
                sidebarPeers.insert(uid,n);
                auto child=roomList->item(n);
                if(!child)child=new QListWidgetItem(roomList);
                set(child,uid==user?display(chat->me):members.value(uid),uid,{},
                    uid==user?(muted||blocked||deaf):quiet.contains(uid),compact?23:27);
            }
        }
    }
    while(roomList->count()>n)delete roomList->takeItem(n);
    if(highlight>=0 && roomList->currentRow()!=highlight)roomList->setCurrentRow(highlight);
    roomList->setProperty("rowsHeight",height);
    roomList->verticalScrollBar()->setValue(saved);
    fitSidebar();
}
// Activity arrives up to ten times per second. A speaker change does not
// change the room order, photos, selection or volume control.
void VoiceController::updateSpeaker(const QString &uid){
    if(auto item=roomList->item(sidebarPeers.value(uid,-1))){
        if(item->data(Person).toString()==uid){
            QSignalBlocker block(roomList);
            item->setData(Talking,speaking.contains(uid));
        }
    }
    if(!peoplePanel)return;
    auto row=people->item(peopleRows.value(uid,-1));
    if(row && row->data(Qt::UserRole).toString()==uid){
        QSignalBlocker block(people);
        paintPerson(row,uid);
    }
}
void VoiceController::fitSidebar(){
    if(!roomList)return;
    auto dest=chat->hiddenSide?mainColumn:sidebar;
    if(dest->indexOf(strip)<0){
        dest->insertWidget(chat->hiddenSide?1:sidebar->indexOf(roomHint)+1,strip);
        strip->setVisible(phase!=Phase::Idle);
    }
    const bool small=chat->compactMode;
    const int cap=qBound(small?54:70,chat->height()/(phase==Phase::Idle?3:4),small?154:211);
    roomList->setFixedHeight(qMin(cap,roomList->property("rowsHeight").toInt()));
    voiceHeader->setFixedHeight(small?26:33);
    if(voiceHeader->property("small").toBool()!=small){
        voiceHeader->setProperty("small",small);
        if(phase!=Phase::Idle)draw();
        scheduleRooms();
    }
}
void VoiceController::chooseRoom(QListWidgetItem *row){
    if(!row || !enabled || !online || refused || !awaitingLeave.isEmpty() ||
       chat->session->demo || chat->session->authPaused() || roomsGuild!=chat->server ||
       row->data(Guild).toString()!=roomsGuild)return;
    const auto cid=row->data(Room).toString();
    for(const auto &room:std::as_const(rooms)){
        if(room.channel!=cid)continue;
        if(phase==Phase::Idle || phase==Phase::Failed){begin(room);return;}
        if(target.guild==room.guild&&target.channel==room.channel){
            if(phase==Phase::Active||phase==Phase::Waiting){
                showPeople();
                auto uid=row->data(Person).toString();
                if(!uid.isEmpty() && peoplePanel){
                    for(int i=0;i<people->count();++i)if(people->item(i)->data(Qt::UserRole)==uid)people->setCurrentRow(i);
                }
            }
            return;
        }
        if(!requested || phase==Phase::Reconnecting || !row->data(Person).toString().isEmpty())return;
        // Do not issue two simultaneous allocations or arm a previously muted mic.
        nextRoom=room;quietSwitch=muted||blocked||deaf||push;deafSwitch=deaf;end();
        if(awaitingLeave.isEmpty())nextRoom={};
        return;
    }
}
void VoiceController::finishSwitch(){
    const auto next=std::exchange(nextRoom,Target{});
    if(next.guild!=chat->server || roomsGuild!=next.guild || next.channel.isEmpty())return;
    for(const auto &r:std::as_const(rooms))if(r.channel==next.channel){begin(r,quietSwitch,deafSwitch);return;}
}
