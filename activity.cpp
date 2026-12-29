// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
#include "voice/controller.hpp"
bool Chat::reading(QString cid) const {
    return cid==channel && following && !detached && isVisible() && !window()->isMinimized() &&
           window()->isActiveWindow() && editor->isEnabled();
}
void Chat::markRead() {
    if(reading(channel) && activity.unread.erase(channel.toStdString())) paintCounts(channel);
}
void Chat::incoming(Obj m,QString sid) {
    incomingBatch({m},sid);
}
void Chat::incomingBatch(const Rows &batch,const QString &sid) {
    if(batch.isEmpty()) return;
    QString body;
    bool changed=false;
    auto affected=batch.first().value("channel_id").toString();
    for(const auto &m:batch) {
        if(m.value("channel_id").toString()!=affected) affected.clear();
        auto alert=recordIncoming(m,sid,changed);
        if(!alert.isEmpty() && (body.isEmpty() || alert=="You were mentioned")) body=alert;
    }
    if(!body.isEmpty()) desk.alert(body,false,sid,batch.first().value("channel_id").toString());
    if(changed) paintCounts(affected);
}
QString Chat::recordIncoming(const Obj &m,const QString &sid,bool &changed) {
    const auto cid=m[QStringLiteral("channel_id")].toString(),mid=id(m);
    if(!validId(cid) || !validId(mid)) return {};
    const auto cidKey=cid.toStdString(),midKey=mid.toStdString();
    // An event can be observed first by the gateway and again by a poll.
    // A replay must not evict a valid cached page or repeat preference lookups.
    if(!xc::less_id(activity.last(cidKey),midKey)) return {};
    const auto author=m[QStringLiteral("author")].toObject();
    const auto authorId=id(author),self=id(me);
    if(server=="dm" && sid=="dm" && validId(authorId) && authorId!=self) {
        if(!channelItems.contains(cid) && channels->count()<4096) {
            addChannel({{"id",cid},{"type",1},{"recipients",Array{author}}},true);
            changed=true;
        }
    }
    bool mentioned=m[QStringLiteral("mention_everyone")].toBool();
    const auto mentions=m[QStringLiteral("mentions")].toArray();
    for(const auto &u:mentions) if(id(u.toObject())==self) {mentioned=true;break;}
    auto rule=alertMode(cid);
    if(cid!=channel && pages.contains(cid)) discardPage(cid);
    auto alert=activity.incoming(cidKey,midKey,sid.toStdString(),
                                 authorId==self || reading(cid),mentioned,rule=="all" || (rule=="inherit" && desk.every->isChecked()));
    if(!alert) return {};
    changed=true;
    if(cid==channel) {
        if(auto unread=activity.unread.get(cidKey)) divider=str(unread->first);
    }
    if(!*alert || muted(sid,cid) || (rule=="mentions" && !mentioned)) return {};
    return QString::fromLatin1(alert);
}
void Chat::paintCounts(const QString &onlyChannel) {
    ++searchRevision;
    const auto &entries=activity.unread.items();
    // An eviction at capacity can affect two servers. For a single ordinary
    // change, only the badge on the affected server needs a widget lookup.
    const bool single=!onlyChannel.isEmpty() && entries.size()<4096;
    const auto *changed=single?activity.unread.get(onlyChannel.toStdString()):nullptr;
    const auto sid=changed?changed->server:(single&&onlyChannel==channel?server.toStdString():std::string{});
    QHash<QString,quint64> counts;
    quint64 total=0,local=0;
    for(const auto &item:entries) {
        const auto &count=item.second;
        total+=count.n;
        if(sid.empty())counts[str(count.server)]+=count.n;
        else if(count.server==sid)local+=count.n;
    }
    if(desk.count!=total) desk.badge(total);
    auto paint=[](QToolButton *button,quint64 count){
        auto badge=button->findChild<QLabel*>(QStringLiteral("badge"));
        if(count) {
            const auto text=count>99?QStringLiteral("99+"):QString::number(count);
            if(badge->text()!=text) badge->setText(text);
        }
        if(badge->isHidden()==(count>0)) badge->setVisible(count>0);
    };
    if(sid.empty()){
        for(auto b=buttons.cbegin();b!=buttons.cend();++b) paint(b.value(),counts.value(b.key()));
    }else if(auto button=buttons.value(str(sid))) paint(button,local);
    if(single) {
        if(auto item=channelItems.value(onlyChannel)) paintChannel(item);
    } else {
        for(auto it=channelItems.cbegin();it!=channelItems.cend();++it) paintChannel(it.value());
    }
    updateConnection();
}
void Chat::paintChannel(QListWidgetItem *item) {
    const auto c=item->data(Qt::UserRole).toJsonObject();
    const auto cid=id(c);
    auto entry=activity.unread.get(cid.toStdString());
    const quint64 n=entry?entry->n:0;
    const auto previous=item->data(Qt::UserRole+1);
    if(!previous.isValid() || previous.toULongLong()!=n) {
        item->setData(Qt::UserRole+1,n);
        item->setText((n?QString(" • %1  ").arg(n):" ")+(favourite(server,cid)?"★  ":"")+titleOf(c));
        if(!previous.isValid() || (previous.toULongLong()>0)!=(n>0)) {
            auto font=item->font();
            if(font.bold()!=(n>0)) {font.setBold(n>0);item->setFont(font);}
            item->setForeground(QColor(n?"#ffffff":"#c1c4cb"));
        }
    }
    if(!presence.isEmpty() && c["type"].toInt()==1 && !c["recipients"].toArray().isEmpty()) {
        auto uid=id(c["recipients"].toArray().first().toObject());
        auto state=presence.value(uid).toString();
        if(!state.isEmpty() && item->data(Qt::UserRole+2).toString()!=state) {
            item->setData(Qt::UserRole+2,state);
            item->setIcon(dot(state));item->setToolTip(state);
        }
    }
}
void Chat::catchUpBackground(QString sid,QString cid,QString after,QString target) {
    // Read one page per turn, giving other conversations a chance to run.
    session->call(route(cid)+"?limit=50&after="+after,[=](Response r){
        if(r.denied() && channel!=cid)discardPage(cid);
        if(live) return;
        if(channel!=cid && r.ok() && r.data.isArray()) {
            auto page=r.data.toArray();
            auto batch=ordered(page,cid,after);
            for(auto &m:batch) m["channel_id"]=cid;
            incomingBatch(batch,sid);
            if(!batch.isEmpty() && page.size()>=xc::page_size)
                activity.continue_check(cid.toStdString());
            else if(batch.isEmpty() || earlier(id(batch.last()),target))
                activity.defer_check(cid.toStdString());
        } else if(channel!=cid && !r.denied()) activity.defer_check(cid.toStdString());
        if(!session->authPaused())background.start(qMax(activity.queued()?2000:8000,session->delay()));
    });
}
void Chat::checkBackground() {
    if(live || session->demo || session->authPaused()) return;
    auto later=[this](int ms){if(!live && !session->authPaused()) background.start(qMax(ms,session->delay()));};
    if(session->delay()) {later(500);return;}
    auto check=activity.next(channel.toStdString());
    auto sid=str(check.server),cid=str(check.channel);
    if(!validId(sid)){later(8000);return;}
    if(!cid.isEmpty()) {
        catchUpBackground(sid,cid,str(check.after),str(check.target));
        return;
    }
    session->call(channelRoute(sid),[=](Response r){
        if(live || r.unauthorized() || session->authPaused()) return;
        if(r.ok() && r.data.isArray()) {
            for(auto v:r.data.toArray()) {
                auto c=v.toObject();
                if(!validId(id(c))) continue;
                auto last=c["last_message_id"].toString();
                activity.observe(sid.toStdString(),id(c).toStdString(),last.toStdString(),id(c)!=channel);
            }
            activity.listed(sid.toStdString());
        }
        later(activity.queued()?250:r.ok()?10000:20000);
    });
}
void Chat::gatewayEvent(QString kind,Obj data) {
    auto cid=data["channel_id"].toString();
    if(kind=="CHANNEL_DELETE"){
        const auto removed=id(data);
        if(!validId(removed))return;
        discardPage(removed);
        if(removed==channel)denyHistory("Channel removed.");
    }else if(kind=="MESSAGE_UPDATE" || kind=="MESSAGE_DELETE" || kind=="MESSAGE_DELETE_BULK"){
        if(!validId(cid))return;
        if(kind=="MESSAGE_DELETE_BULK"){
            QSet<QString> removed;
            for(const auto &item:data["ids"].toArray())
                if(validId(item.toString()))removed.insert(item.toString());
            if(!removed.isEmpty())messageRevision(cid,{},removed);
        }else if(validId(id(data))){
            if(kind=="MESSAGE_UPDATE")messageRevision(cid,data,{});
            else messageRevision(cid,{},{id(data)});
        }
    }else if(kind=="MESSAGE_CREATE") {
        auto sid=data["guild_id"].toString(str(activity.server_of(cid.toStdString())));
        incoming(data,sid.isEmpty()?"dm":sid);
        if(channel==cid) nudge();
    } else if(kind=="PRESENCE_UPDATE" || kind=="GUILD_CREATE" || kind=="READY") {
        auto list=kind=="PRESENCE_UPDATE"?Array{data}:data["presences"].toArray();
        for(auto v:list) {
            auto o=v.toObject();
            auto uid=id(o["user"].toObject()),state=o["status"].toString();
            if(!validId(uid) || !(state=="online" || state=="idle" || state=="dnd" || state=="offline")) continue;
            if(presence.size()>=8192 && !presence.contains(uid)) presence.erase(presence.begin());
            presence[uid]=state;
        }
        for(auto d:content->findChildren<QLabel*>("presence")) {
            auto status=presence.value(d->property("uid").toString()).toString();
            d->setVisible(!status.isEmpty());
            if(!status.isEmpty()) {d->setPixmap(dot(status).pixmap(d->size()));d->setToolTip(status);}
        }
        paintCounts();
    } else if(kind.startsWith("MESSAGE_REACTION_") && cid==channel) {
        auto mid=data["message_id"].toString();
        auto emoji=data["emoji"].toObject();
        if(kind=="MESSAGE_REACTION_ADD" || kind=="MESSAGE_REACTION_REMOVE")
            applyReaction(mid,emoji,kind.endsWith("_ADD"),data["user_id"].toString()==id(me));
        if(kind=="MESSAGE_REACTION_REMOVE_ALL" || kind=="MESSAGE_REACTION_REMOVE_EMOJI") {
            for(auto &m:rows) if(id(m)==mid) {
                Array keep;
                if(kind.endsWith("_EMOJI")) for(auto v:m["reactions"].toArray())
                    if(emojiCode(v.toObject()["emoji"].toObject())!=emojiCode(emoji)) keep.append(v);
                m["reactions"]=keep;
                if(rendered.contains(mid)) reactions(rendered[mid],m);
                break;
            }
        }
    }
}
