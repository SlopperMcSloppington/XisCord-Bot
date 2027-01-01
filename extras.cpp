// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
static QString favouriteKey(QString uid,QString sid,QString cid) {
    return "favourites/"+uid+"/"+(cid.isEmpty()?"server/"+sid:"chat/"+cid);
}
bool Chat::favourite(QString sid,QString cid) const {
    return preferences.value(favouriteKey(id(me),sid,cid),false).toBool();
}
void Chat::toggleFavourite(QString sid,QString cid) {
    if(sid.isEmpty() || (sid=="dm" && cid.isEmpty())) return;
    ++searchRevision;
    auto key=favouriteKey(id(me),sid,cid);
    if(favourite(sid,cid)) preferences.remove(key);else preferences.setValue(key,true);
    if(cid.isEmpty()) arrangeServers();
    else refreshChannelLabels();
    updateMuteMenu();
}
void Chat::arrangeServers() {
    QStringList starred,others;
    for(const auto &sid:std::as_const(serverOrder)) {
        auto b=buttons.value(sid);
        if(!b) continue;
        const bool on=favourite(sid,{});
        b->setToolTip((on?"★ ":"")+servers.value(sid).toHtmlEscaped());
        b->setStyleSheet(on?"QToolButton#server{border-right:3px solid #ecbd59;}":"");
        (on?starred:others).append(sid);
    }
    starred.append(others);
    int position=buttons.contains("dm")?1:0;
    for(const auto &sid:std::as_const(starred)) {
        auto button=buttons.value(sid);
        if(icons->itemAt(position)->widget()!=button) {
            icons->removeWidget(button);icons->insertWidget(position,button);
        }
        ++position;
    }
}
void Chat::refreshChannelLabels() {
    // Restore the original order when a favourite is removed. Preserve the
    // selected item without triggering a channel change and a second load.
    auto selected=channels->currentItem();
    const bool blocked=channels->blockSignals(true);
    struct Ranked {QListWidgetItem *item; bool starred; int order;};
    QVector<Ranked> sorted;
    starredDms=0;
    for(int i=0;i<channels->count();++i) {
        auto row=channels->item(i);
        auto c=row->data(Qt::UserRole).toJsonObject();
        if(c.isEmpty()) continue;
        if(row->data(Qt::UserRole+1).isValid()) row->setData(Qt::UserRole+1,QVariant());
        if(server=="dm") {
            const bool on=favourite(server,id(c));
            if(on) ++starredDms;
            sorted.append({row,on,row->data(Qt::UserRole+3).toInt()});
        }
    }
    std::sort(sorted.begin(),sorted.end(),[](const Ranked &a,const Ranked &b){
        return a.starred!=b.starred?a.starred:a.order<b.order;
    });
    for(int i=0;i<sorted.size();++i) {
        auto row=sorted.at(i).item;
        if(channels->item(i)!=row) channels->insertItem(i,channels->takeItem(channels->row(row)));
    }
    if(selected && channels->currentItem()!=selected) channels->setCurrentItem(selected);
    channels->blockSignals(blocked);
    paintCounts();
}
void Chat::openAlert(QString sid,QString cid) {
    if(!validId(cid) || !buttons.contains(sid)) return;
    if(server==sid && channel==cid) {bottom();markRead();editor->setFocus();return;}
    // A notification explicitly targets the newest messages, even if a normal switch would resume history.
    places.erase(cid.toStdString());
    switchTo(sid,cid);
}
QString Chat::alertMode(QString cid) const {
    return preferences.value("alertMode/"+id(me)+"/"+cid,"inherit").toString();
}
void Chat::channelAlerts() {
    if(channel.isEmpty()) {status("Open a conversation first.");return;}
    auto cid=channel,sid=server;
    auto d=new QDialog(this);
    d->setWindowTitle("Conversation notifications");d->setAttribute(Qt::WA_DeleteOnClose);
    auto form=box(d,false,{20,18,20,18},10);
    form->addWidget(label(heading->text(),"name"));
    auto choice=new QComboBox;
    choice->addItem("Use default","inherit");
    choice->addItem("All messages","all");
    choice->addItem("Only @mentions","mentions");
    choice->addItem("Silent · keep badges","mute");
    choice->setCurrentIndex(qMax(0,choice->findData(preferences.value("muted/"+id(me)+"/conversation/"+cid).toBool()?"mute":alertMode(cid))));
    form->addWidget(choice);
    if(muted(sid)) form->addWidget(label("The server mute takes priority.","hint"));
    auto actions=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    connect(actions,&QDialogButtonBox::rejected,d,&QDialog::reject);
    connect(actions,&QDialogButtonBox::accepted,d,[=]{
        auto mode=choice->currentData().toString();
        preferences.setValue("alertMode/"+id(me)+"/"+cid,mode=="mute"?QString("inherit"):mode);
        setMuted(sid,cid,mode=="mute");
        d->accept();
    });
    form->addWidget(actions);d->open();
}
void Chat::setupExtras(QMenu *menu) {
    menu->addAction("Pinned messages…\tCtrl+P",this,&Chat::showPins);
    starServer=menu->addAction("Favourite this server");
    starChannel=menu->addAction("Favourite this conversation");
    for(auto action:{starServer,starChannel}) action->setCheckable(true);
    connect(starServer,&QAction::triggered,this,[this]{toggleFavourite(server,{});});
    connect(starChannel,&QAction::triggered,this,[this]{toggleFavourite(server,channel);});
    channels->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(channels,&QWidget::customContextMenuRequested,this,[this](QPoint p){
        auto item=channels->itemAt(p);
        if(!item) return;
        auto sid=server,cid=id(item->data(Qt::UserRole).toJsonObject());
        if(!validId(cid)) return;
        auto menu=new QMenu(channels);menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(favourite(sid,cid)?"Remove favourite":"Add to favourites",this,[=]{toggleFavourite(sid,cid);});
        menu->popup(channels->viewport()->mapToGlobal(p));
    });
}
void Chat::pin(QString mid,bool value) {
    if(!validId(mid) || !validId(channel)) return;
    const auto cid=channel;
    session->call(route(cid)+"/pins/"+mid,[this,cid,mid,value](Response r){
        discardPage(cid);
        if(channel!=cid) return;
        if(!r.ok()) {status(r.error);return;}
        applyRevisions({{mid,Obj{{"pinned",value}}}},{});
        status(value?"Message pinned.":"Message unpinned.");
    },value?"PUT":"DELETE");
}
void Chat::showPins() {
    if(!validId(channel) || activity.poll.denied) return;
    auto d=new QDialog(this);
    d->setProperty("historyChannel",channel);
    d->setWindowTitle("Pinned messages");d->setAttribute(Qt::WA_DeleteOnClose);
    d->resize(485,370);
    auto form=box(d,false,{18,16,18,16},9);
    form->addWidget(label(heading->text(),"name"));
    auto list=new QListWidget;
    list->setObjectName("pins");
    form->addWidget(list,1);
    auto info=label("Loading…","hint",true);
    info->setObjectName("pinInfo");form->addWidget(info);
    auto actions=box(nullptr,true,{},8);
    auto more=new QPushButton("Older pins"),jumpHere=new QPushButton("Jump to message"),close=new QPushButton("Close");
    more->setObjectName("olderPins");more->hide();
    for(auto b:{more,jumpHere,close}) actions->addWidget(b);
    form->addLayout(actions);
    const auto cid=channel;
    auto open=[this,d,cid,list]{
        if(!list->currentItem() || channel!=cid) return;
        auto mid=list->currentItem()->data(Qt::UserRole).toString();
        d->accept();jumpTo(mid);
    };
    connect(more,&QPushButton::clicked,d,[this,d,cid,more]{pagePins(d,cid,more->property("before").toString());});
    connect(close,&QPushButton::clicked,d,&QDialog::reject);
    connect(jumpHere,&QPushButton::clicked,d,open);
    connect(list,&QListWidget::itemActivated,d,open);
    d->open();pagePins(d,cid,{});
}
void Chat::pagePins(QDialog *d,QString cid,QString before) {
    if(channel!=cid) return;
    auto more=d->findChild<QPushButton*>("olderPins");
    more->hide();
    auto routePins=route(cid)+"/pins?limit=50";
    if(!before.isEmpty()) routePins+="&before="+QString::fromLatin1(QUrl::toPercentEncoding(before));
    session->call(routePins,[this,cid,version=historyVersion,dialog=QPointer<QDialog>(d)](Response r){
        if(!dialog || cid!=channel || activity.poll.denied) return;
        auto list=dialog->findChild<QListWidget*>("pins");
        auto info=dialog->findChild<QLabel*>("pinInfo");
        auto more=dialog->findChild<QPushButton*>("olderPins");
        if(version!=historyVersion){info->setText("Messages changed. Reopen pins to refresh.");return;}
        auto obj=r.data.toObject();
        if(!r.ok() || !obj["items"].isArray()) {info->setText(r.ok()?"Cannot read pins.":r.error);return;}
        list->clear();
        QString cursor;
        for(auto v:obj["items"].toArray()) {
            auto p=v.toObject(),m=p["message"].toObject();
            cursor=p["pinned_at"].toString();
            if(!validId(id(m)) || m["channel_id"].toString(cid)!=cid) continue;
            auto text=m["content"].toString();
            if(text.contains("||")) text="[SPOILER]";
            else text=emojiLabels(text);
            if(text.isEmpty()) text="Attachment";
            auto entry=new QListWidgetItem(display(m["author"].toObject())+"   ·   "+text.simplified().left(140),list);
            entry->setData(Qt::UserRole,id(m));
            entry->setSizeHint({0,33});
            if(list->count()>=50) break;
        }
        more->setProperty("before",cursor);
        more->setVisible(obj["has_more"].toBool() && !cursor.isEmpty());
        if(list->count()) list->setCurrentRow(0);
        info->setText(list->count()?"Select a pin to see it in context.":"No pinned messages available.");
    });
}
