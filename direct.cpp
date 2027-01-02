// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"

namespace {
QString peerOf(const Obj &c) {
    const auto peers=c.value("recipients").toArray();
    return peers.size()==1?id(peers.first().toObject()):QString();
}
bool allowedPeer(const Obj &person,const QString &self) {
    return !person.value("bot").toBool() && !person.value("system").toBool() &&
        xc::dm_recipient(id(person).toStdString(),self.toStdString());
}
}
void Chat::setupDirect(QBoxLayout *side) {
    directTools=panel("directTools");
    auto row=box(directTools,true,{9,6,9,4},5);
    recipientId=new QLineEdit;
    recipientId->setObjectName("dmRecipient");
    recipientId->setPlaceholderText("Discord user ID");
    recipientId->setAccessibleName("Discord user ID");
    recipientId->setToolTip("Paste a user ID to open an existing or new conversation. No message is sent.");
    recipientId->setMinimumWidth(35);
    recipientId->setMaxLength(64);
    openDirect=symbolButton("openDm","openDm","Open DM");
    openDirect->setToolTip("Open a direct message · Enter");
    openDirect->setFixedSize(34,32);
    row->addWidget(recipientId,1);
    row->addWidget(openDirect);
    connect(openDirect,&QPushButton::clicked,this,[this]{openDm(recipientId->text().trimmed());});
    connect(recipientId,&QLineEdit::returnPressed,openDirect,&QPushButton::click);
    side->addWidget(directTools);
    directTools->hide();
}
void Chat::showInbox(QString requested) {
    for(const auto &cid:std::as_const(directOrder))addChannel(directChats.value(cid));
    refreshChannelLabels();
    if(auto item=channelItems.value(requested)){
        status();channels->setCurrentItem(item);
    }else{
        if(!requested.isEmpty())status("That DM is no longer in this inbox. Reopen it by user ID.");
        else status();
        emptyPanel->show();
        emptyTitle->setText("Direct Messages");
        emptyNote->setText(session->demo
            ?"Select a sample conversation or enter a user ID from 2 to 6."
            :"Select a conversation or enter a Discord user ID to open its history. New DMs appear here while the bot is connected. The list clears on sign out.");
    }
}
bool Chat::rememberDm(const QString &cid,const Obj &person) {
    const auto uid=id(person);
    if(!xc::dm_recipient(cid.toStdString(),id(me).toStdString()) || !allowedPeer(person,id(me)) || cid==uid)return false;
    const auto key=cid.toStdString();
    const auto prior=destinations.get(key);
    if((prior && prior->server!="dm") || xc::positive(activity.server_of(key)) ||
       (server!="dm" && (channel==cid || channelItems.contains(cid))))return false;
    const bool known=directChats.contains(cid);
    if(known && peerOf(directChats.value(cid))!=uid)return false;

    // Keep only the IDs and display names in the inbox index.
    const auto username=person.value("username").toString().simplified().left(64);
    const auto name=person.value("global_name").toString().simplified().left(64);
    const Obj user{{"id",uid},{"username",username.isEmpty()?uid:username},{"global_name",name}};
    const Obj c{{"id",cid},{"type",1},{"recipients",Array{user}}};
    constexpr int capacity=512;
    if(!known && directOrder.size()>=capacity){
        const int last=directOrder.size()-1;
        const auto stale=directOrder.takeAt(directOrder.last()==channel?last-1:last);
        directChats.remove(stale);destinations.erase(stale.toStdString());
        activity.unread.erase(stale.toStdString());
        if(server=="dm"){
            QSignalBlocker block(channels);
            if(favourite("dm",stale))--starredDms;
            delete channelItems.take(stale);
        }
        paintCounts();
    }
    if(known)directOrder.removeOne(cid);
    directOrder.prepend(cid);directChats.insert(cid,c);
    index("dm",c);
    if(server!="dm")return true;
    if(auto item=channelItems.value(cid)){
        QSignalBlocker block(channels);
        const int front=favourite("dm",cid)?0:starredDms;
        if(channels->row(item)!=front){
            auto current=channels->currentItem();
            channels->insertItem(front,channels->takeItem(channels->row(item)));
            channels->setCurrentItem(current);
        }
        item->setData(Qt::UserRole+3,--nextDmOrder);
        if(item->data(Qt::UserRole).toJsonObject()!=c){
            item->setData(Qt::UserRole,c);
            item->setIcon(QIcon(circle(22,titleOf(c),uid)));
            item->setData(Qt::UserRole+1,QVariant());
            item->setToolTip(titleOf(c).toHtmlEscaped()+" · "+uid);
            paintChannel(item);
            if(cid==channel){
                heading->setText(titleOf(c));heading->setToolTip(titleOf(c).toHtmlEscaped());
                editor->setPlaceholderText("Message @"+titleOf(c));
            }
        }
    }else{
        addChannel(c,true);
        paintChannel(channelItems.value(cid));
    }
    return true;
}
void Chat::openDm(QString uid) {
    if(session->authPaused() || !openDirect->isEnabled())return;
    if(!xc::dm_recipient(uid.toStdString(),id(me).toStdString())){
        status("Enter the numeric Discord user ID of someone other than this bot.");return;
    }
    for(auto it=directChats.cbegin();it!=directChats.cend();++it){
        if(peerOf(it.value())==uid){
            const auto cid=it.key();
            recipientId->clear();status();switchTo("dm",cid);return;
        }
    }
    // Only an explicit Open DM or Message author action may create a channel.
    // A late reply must never redirect an editor to a different recipient.
    const auto key=epoch;
    openDirect->setEnabled(false);recipientId->setReadOnly(true);
    status("Opening direct message…");
    session->call("/users/@me/channels",[this,key,uid](Response r){
        openDirect->setEnabled(true);recipientId->setReadOnly(false);
        if(session->authPaused() || epoch!=key)return;
        if(!r.ok()){status(r.error);return;}
        const auto c=r.data.toObject();
        if(c.value("type").toInt(-1)!=1 || c.contains("guild_id") || peerOf(c)!=uid ||
           !rememberDm(id(c),c.value("recipients").toArray().first().toObject())){
            status("Discord did not return a one-to-one DM with that user.");return;
        }
        recipientId->clear();status();switchTo("dm",id(c));
    },"POST",{{"recipient_id",uid}});
}
void Chat::directEvent(const QString &kind,const Obj &data) {
    const auto cid=data.value("channel_id").toString();
    if(session->authPaused() || !validId(cid) || data.contains("guild_id") || data.contains("webhook_id") ||
       (data.contains("channel_type") && data.value("channel_type").toInt(-1)!=1))return;
    if(kind=="MESSAGE_CREATE"){
        const auto author=data.value("author").toObject();
        if(!validId(id(data)) || !xc::less_id(activity.last(cid.toStdString()),id(data).toStdString()))return;
        if(id(author)==id(me)){
            if(!directChats.contains(cid))return;
        }else if(!rememberDm(cid,author))return;
        incoming(data,"dm");
        if(channel==cid)nudge();
        return;
    }
    if(!directChats.contains(cid))return;
    if(kind=="MESSAGE_UPDATE" || kind=="MESSAGE_DELETE" || kind=="MESSAGE_REACTION_ADD" ||
       kind=="MESSAGE_REACTION_REMOVE" || kind=="MESSAGE_REACTION_REMOVE_ALL" ||
       kind=="MESSAGE_REACTION_REMOVE_EMOJI")gatewayEvent(kind,data);
}
