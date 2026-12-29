// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
QLabel *Chat::avatar(Obj person,int size) {
    auto photo=label();
    photo->setFixedSize(size,size);
    if((size==48 || size==30) && (session->demo || !session->verifiedBot().isEmpty())) {
        auto d=new QLabel(photo);
        d->setObjectName("presence");
        int dsize=size==48?18:13;
        d->setGeometry(size-dsize,size-dsize,dsize,dsize);
    }
    setAvatar(photo,person);
    return photo;
}
void Chat::setAvatar(QLabel *photo,const Obj &person) {
    media->avatar(photo,person,photo->width());
    if(auto d=photo->findChild<QLabel*>("presence")) {
        d->setProperty("uid",id(person));
        const auto state=presence.value(id(person)).toString();
        d->setVisible(!state.isEmpty());
        d->setToolTip(state);
        if(!state.isEmpty()) d->setPixmap(dot(state).pixmap(d->size()));
        else d->clear();
    }
}
QWidget *Chat::message(const Obj &m,bool compact,bool unread) {
    auto widget=new MessageRow;
    widget->setObjectName("message");
    widget->grouped=compact;
    widget->setProperty("messageId",id(m));
    widget->setAttribute(Qt::WA_StyledBackground);
    widget->setProperty("compact",compact);
    widget->setProperty("unread",unread);
    int pad=compactMode?(compact?1:4):(compact?2:9);
    const int avatarSize=compactMode?30:48;
    auto column=box(widget,false,{compactMode?9:20,pad,compactMode?8:18,pad},compactMode?3:7);
    if(unread) {
        auto line=label("New messages","unread");
        line->setAlignment(Qt::AlignRight);column->addWidget(line);
    }
    auto parent=m["referenced_message"].toObject();
    if(!parent.isEmpty()) {
        auto quote=box(nullptr,true,{23,0,0,0},7);
        quote->addWidget(picture("reply_curve",31));
        auto who=parent["author"].toObject();
        if(validId(id(who))) quote->addWidget(avatar(who,24));
        auto name=label(display(who),"refName");
        name->setMaximumWidth(140);
        quote->addWidget(name);
        QString text=parent["content"].toString();
        auto ref=new MessageText(text.isEmpty()?"Attachment":text.replace('\n',' '),true,media);
        ref->setObjectName("ref");
        const auto refId=id(parent);
        const auto room=m["message_reference"].toObject()["channel_id"].toString(channel);
        if(validId(refId) && room==channel) {
            ref->jump=[this,refId]{jumpTo(refId);};
            ref->setToolTip("Jump to original message");
            auto arrow=tool({},"Jump to original message",14);
            arrow->setText("↗");
            connect(arrow,&QToolButton::clicked,widget,[this,refId]{jumpTo(refId);});
            quote->addWidget(ref,1);
            quote->addWidget(arrow);
        } else quote->addWidget(ref,1);
        column->addLayout(quote);
    }
    if(m.value("pinned").toBool()) column->addWidget(label("★  Pinned","hint"));
    auto row=box(nullptr,true,{},compactMode?7:13);
    auto author=m["author"].toObject();
    if(compact) {
        auto time=widget->time=label(QDateTime::fromString(m["timestamp"].toString(),Qt::ISODate).toLocalTime().toString("HH:mm"),"stamp");
        time->setFixedWidth(compactMode?36:48);time->setAlignment(Qt::AlignCenter);time->setToolTip(display(author).toHtmlEscaped());
        row->addWidget(time,0,Qt::AlignTop);
    } else {
        widget->portrait=validId(id(author))?avatar(author,avatarSize):picture("discord_placeholder",avatarSize);
        row->addWidget(widget->portrait,0,Qt::AlignTop);
    }
    auto main=widget->details=box(nullptr,false,{},compactMode?2:5);
    if(!compact) {
        auto head=box(nullptr,true,{},8);
        auto name=widget->author=label(display(author),"name");
        name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        head->addWidget(name,1);
        widget->time=label(stamp(m["timestamp"].toString()),"stamp");
        head->addWidget(widget->time);
        main->addLayout(head);
    }
    auto bind=[this,widget](QWidget *target){
        target->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(target,&QWidget::customContextMenuRequested,target,[this,target,widget](QPoint where){
            auto mid=widget->property("messageId").toString();
            for(auto &current:rows) if(id(current)==mid) {options(current,target->mapToGlobal(where));break;}
        });
    };
    bind(widget);
    QString text=m["content"].toString();
    for(auto item:m["mentions"].toArray()) {
        const auto user=item.toObject();
        if(!validId(id(user))) continue;
        auto name=user["username"].toString();
        static const QRegularExpression validName("^[A-Za-z0-9_.]{1,32}$");
        if(validName.match(name).hasMatch())
            text.replace("<@"+id(user)+">","@"+name).replace("<@!"+id(user)+">","@"+name);
    }
    auto attachments=m["attachments"].toArray();
    auto embeds=Media::embeds(m);
    if(text.isEmpty() && attachments.isEmpty() && embeds.isEmpty() && !session->messageContent &&
       id(m.value("author").toObject())!=id(me) && m.value("type").toInt()==0)
        text="Message unavailable · Message Content is off";
    MessageText *body=nullptr;
    if(!text.isEmpty() || (attachments.isEmpty() && embeds.isEmpty())) {
        body=widget->text=new MessageText(text,false,media,reveals.value(id(m)));
        body->setObjectName("body");
        bind(body);
        main->addWidget(body);
    }
    QSet<QString> seen;
    for(auto v:attachments) if(v.isObject()) {
        auto o=v.toObject();
        auto key=o["id"].toString(o["url"].toString(o["demo_path"].toString()));
        auto mid=id(m);
        main->addWidget(media->attachment(o,false,shownFiles.value(mid).contains(key),[this,mid,key]{shownFiles[mid].insert(key);}));
        seen.insert(o["url"].toString());
    }
    Rows hidden;
    for(auto o:embeds) {
        auto url=o["url"].toString();
        if(url.isEmpty() || seen.contains(url)) continue;
        seen.insert(url);
        if(body && body->hasSpoilers()) {
            if(body->hides(url)) {hidden<<o;continue;}
            if(!text.contains(url)) continue;
        }
        main->addWidget(media->attachment(o,true));
    }
    if(body && body->hasSpoilers()) body->revealed=[this,hidden,main,body,mid=id(m)](QString value) mutable {
        reveals[mid]=body->expandedParts();
        for(int i=hidden.size()-1;i>=0;--i) if(value.contains(hidden[i]["url"].toString())) {
            auto item=hidden.takeAt(i);
            item["flags"]=item["flags"].toInt()&~8;
            main->addWidget(media->attachment(item,true));
        }
    };
    if(!m["edited_timestamp"].isNull() && !m["edited_timestamp"].isUndefined())
        main->addWidget(label("(edited)","stamp"),0,Qt::AlignRight);
    reactions(widget,m);
    row->addLayout(main,1);
    column->addLayout(row);
    return widget;
}
void Chat::options(Obj m,QPoint pos) {
    auto widget=rendered.value(id(m));
    if(!widget) return;
    auto menu=new QMenu(widget);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto cid=channel;
    menu->addAction("Add reaction…",this,[=]{
        emojiPicker(this,pos,[=](Obj e){if(channel==cid) react(m,e);});
    });
    const bool pinned=m.value("pinned").toBool();
    menu->addAction(pinned?"Unpin message":"Pin message",this,[=]{if(channel==cid) pin(id(m),!pinned);});
    menu->addAction("Reply",this,[=]{setReply(m);});
    menu->addAction("Copy text",this,[=]{QApplication::clipboard()->setText(m["content"].toString());});
    if(id(m["author"].toObject())==id(me)) {
        menu->addSeparator();
        menu->addAction("Edit…",this,[=]{edit(m);});
        menu->addAction("Delete…",this,[=]{remove(m);});
    }
    menu->popup(pos);
}
void Chat::reactions(QWidget *widget,const Obj &m) {
    auto row=static_cast<MessageRow*>(widget);
    if(!row->reactionBar) {
        if(m["reactions"].toArray().isEmpty()) return;
        row->plain=false;
        row->reactionBar=panel("reactions");
        row->details->addWidget(row->reactionBar);
    }
    auto bar=row->reactionBar;
    auto grid=static_cast<QGridLayout*>(bar->layout());
    if(!grid) {
        grid=new QGridLayout(bar);grid->setContentsMargins(0,0,0,0);
        grid->setHorizontalSpacing(4);grid->setVerticalSpacing(3);grid->setColumnStretch(4,1);
    }
    while(grid->count()) {
        auto item=grid->takeAt(0);
        item->widget()->hide();item->widget()->deleteLater();delete item;
    }
    int n=0;
    for(auto v:m["reactions"].toArray()) {
        auto reaction=v.toObject(),emoji=reaction["emoji"].toObject();
        if(emojiCode(emoji).isEmpty()) continue;
        auto name=emoji["name"].toString();
        if(!id(emoji).isEmpty()) name=":"+name+":";
        auto b=new QToolButton;
        b->setObjectName("reaction");
        b->setCheckable(true);b->setChecked(reaction["me"].toBool());
        b->setText((name.size()>6?name.left(5)+"…":name)+" "+QString::number(reaction["count"].toInt(1)));
        b->setToolTip((b->isChecked()?"Remove ":"Add ")+name);
        b->setCursor(Qt::PointingHandCursor);
        b->setMaximumWidth(73);
        if(validId(id(emoji)) && !lowMemory) media->emoji(id(emoji),[button=QPointer<QToolButton>(b),reaction](QString data){
            if(!button || data.isEmpty()) return;
            QPixmap pm;
            if(pm.loadFromData(QByteArray::fromBase64(data.toLatin1()),"PNG")) {
                button->setIcon(pm);button->setIconSize({17,17});button->setText(QString::number(reaction["count"].toInt(1)));
            }
        });
        connect(b,&QToolButton::clicked,this,[=](bool checked){b->setChecked(!checked);react(m,emoji);});
        grid->addWidget(b,n/4,n%4,Qt::AlignLeft);
        if(++n>=20) break;
    }
    bar->setVisible(n>0);
}
void Chat::react(Obj m,Obj emoji) {
    auto mid=id(m),code=emojiCode(emoji);
    if(sending || code.isEmpty() || !rendered.contains(mid) || reacting.contains(mid+":"+code)) return;
    bool add=true;
    for(auto current:rows) if(id(current)==mid) for(auto v:current["reactions"].toArray()) {
        auto r=v.toObject();
        if(emojiCode(r["emoji"].toObject())==code) add=!r["me"].toBool();
    }
    auto path=route(channel)+"/"+mid+"/reactions/"+QString::fromLatin1(QUrl::toPercentEncoding(code))+"/@me";
    reacting.insert(mid+":"+code);
    auto cid=channel;
    session->call(path,[=](Response r){
        reacting.remove(mid+":"+code);
        if(cid!=channel) return;
        if(!r.ok()) status(r.error);
        else applyReaction(mid,emoji,add,true);
    },add?"PUT":"DELETE");
}
void Chat::applyReaction(QString mid,Obj emoji,bool add,bool mine) {
    for(auto &m:rows) if(id(m)==mid) {
        m["reactions"]=changedReaction(m["reactions"].toArray(),emoji,add,mine);
        if(rendered.contains(mid)) reactions(rendered[mid],m);
        return;
    }
}
void Chat::setReply(Obj m) {
    reply={{"id",id(m)},{"author",m["author"]}};
    updateContext();editor->setFocus();
}
void Chat::edit(Obj m) {
    if(id(m["author"].toObject())!=id(me)) return;
    auto d=new QDialog(this);
    d->setProperty("historyChannel",channel);
    d->setProperty("historyMessage",id(m));
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle("Edit message");d->setMinimumWidth(360);
    auto layout=box(d,false,{16,16,16,16},12);
    auto field=new QPlainTextEdit;
    field->setPlainText(m["content"].toString());
    layout->addWidget(field);
    auto actions=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    layout->addWidget(actions);
    connect(actions,&QDialogButtonBox::rejected,d,&QDialog::reject);
    auto cid=channel;
    connect(actions,&QDialogButtonBox::accepted,d,[=]{
        auto text=field->toPlainText();
        if(text.trimmed().isEmpty() || text.toUcs4().size()>2000) {status("Use between 1 and 2,000 characters.");return;}
        d->accept();
        if(cid==channel) change("PATCH",id(m),payload(text,{},true));
    });
    d->open();
}
void Chat::remove(Obj m) {
    if(id(m["author"].toObject())!=id(me)) return;
    auto confirm=new QMessageBox(QMessageBox::Question,"Delete message","Delete this message permanently?",
        QMessageBox::Yes|QMessageBox::No,this);
    confirm->setDefaultButton(QMessageBox::No);
    confirm->setAttribute(Qt::WA_DeleteOnClose);
    auto cid=channel;
    connect(confirm,&QMessageBox::finished,this,[=](int choice){
        if(choice==QMessageBox::Yes && cid==channel) change("DELETE",id(m));
    });
    confirm->open();
}
