// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
#include "gateway.hpp"
#include "voice/controller.hpp"
// An opaque scrolling surface lets Qt move already painted pixels when
// the user scrolls. The theme supplies the same background as the chat.
class ChatSurface final : public QWidget {
public:
    ChatSurface() {
        setObjectName("chat");
        setAttribute(Qt::WA_OpaquePaintEvent);
    }
    void paintEvent(QPaintEvent *e) override {
        QPainter painter(this);
        painter.fillRect(e->rect(),palette().window());
    }
};
Chat::Chat(QWidget *owner,Session *client,std::function<void()> logout):
    QWidget(owner),session(client),desk(owner),me(session->me) {
    session->setParent(this);
    setObjectName("chat");
    if(session->demo) presence=session->demo->statuses;
    auto layout=box(this,true);
    rail=panel("rail");auto stack=panel("rail");
    icons=box(stack,false,{0,6,0,6},2);
    icons->setAlignment(Qt::AlignTop);
    auto scroller=scrolling(stack);
    scroller->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rail->setFixedWidth(76);
    auto railBody=box(rail,false,{0,10,0,0},8);
    home=tool({},"Quick switch · Ctrl+K",42);
    home->setIcon(QIcon(rootPath()+"/xiscord.svg"));
    home->setObjectName("quickSwitch");
    connect(home,&QToolButton::clicked,this,&Chat::quickSwitch);
    railBody->addWidget(home,0,Qt::AlignHCenter);
    auto line=panel("railRule");line->setFixedSize(34,2);
    railBody->addWidget(line,0,Qt::AlignHCenter);
    railBody->addWidget(scroller,1);
    layout->addWidget(rail);

    middle=panel("sidebar");
    middle->setFixedWidth(260);
    auto side=box(middle);
    serverTitle=panel("serverTitle");serverTitle->setFixedHeight(52);
    auto titleRow=box(serverTitle,true,{16,0,9,0},4);
    serverName=label("Loading servers…","header");
    serverName->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    titleRow->addWidget(serverName,1);
    auto switcher=tool({},"Find a server or channel · Ctrl+K");
    switcher->setIcon(symbolIcon("search"));switcher->setIconSize({18,18});
    connect(switcher,&QToolButton::clicked,this,&Chat::quickSwitch);
    titleRow->addWidget(switcher);
    side->addWidget(serverTitle);
    setupDirect(side);
    channels=new QListWidget;
    channels->setObjectName("channelList");
    channels->setAccessibleName("Text channels");
    channels->setUniformItemSizes(true);
    channels->setTextElideMode(Qt::ElideRight);
    channels->setMinimumHeight(38);
    channelIcon=symbolIcon("hash",QColor("#969eae"));
    connect(channels,&QListWidget::itemClicked,this,&Chat::collapseSection);
    channels->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    channels->setIconSize({18,18});
    channels->setVerticalScrollMode(QListWidget::ScrollPerPixel);
    connect(channels,&QListWidget::currentItemChanged,this,&Chat::chooseChannel);
    side->addWidget(channels,1);
    layout->addWidget(middle);

    auto main=box();
    layout->addLayout(main,1);
    chatTitle=panel("chatTitle");chatTitle->setFixedHeight(52);
    auto head=headerBox=box(chatTitle,true,{16,0,15,0},8);
    sidebarToggle=tool({},"Show or hide sidebars",18);
    sidebarToggle->setObjectName("sidebarToggle");
    sidebarToggle->setIcon(symbolIcon("menu"));sidebarToggle->setIconSize({19,19});
    sidebarToggle->hide();
    head->addWidget(sidebarToggle);
    connect(sidebarToggle,&QToolButton::clicked,this,[this]{hiddenSide=!hiddenSide;syncSidebar();});
    symbol=label();symbol->setPixmap(symbolIcon("hash").pixmap(23,23));head->addWidget(symbol);
    heading=singleLine("XisCord","header");
    heading->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
    heading->setMinimumWidth(0);
    head->addWidget(heading);
    topicLabel=singleLine({},"hint");
    topicLabel->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    head->addWidget(topicLabel,1);
    if(session->demo){
        auto back=symbolButton("exitPreview","exit","Exit preview");
        back->setToolTip("Exit preview · Ctrl+L");
        connect(back,&QPushButton::clicked,this,logout);head->addWidget(back);
    }
    auto action=[head](QString icon,QString tip){
        auto b=tool({},tip,19);
        b->setIcon(symbolIcon(icon));b->setIconSize({20,20});
        head->addWidget(b);return b;
    };
    pinButton=action("pin","Pinned messages · Ctrl+P");
    connect(pinButton,&QToolButton::clicked,this,&Chat::showPins);
    auto refreshButton=action("refresh","Refresh messages · F5");
    connect(refreshButton,&QToolButton::clicked,this,&Chat::manualRefresh);
    auto find=action("search","Find in loaded messages · Ctrl+F");
    find->setObjectName("searchChat");
    connect(find,&QToolButton::clicked,this,[this]{
        findPanel->show();findText->setFocus();findText->selectAll();findMessages(true);
    });
    main->addWidget(chatTitle);
    setupFind(main);
    notice=label({},"hint",true);
    notice->setContentsMargins(20,6,20,6);
    auto feedback=box(nullptr,true);
    feedback->addWidget(notice,1);
    checkLogin=new QPushButton("Check login");
    checkLogin->setAutoDefault(false);checkLogin->hide();
    checkLogin->setToolTip("Check this account once without retrying the call (F5)");
    connect(checkLogin,&QPushButton::clicked,this,&Chat::manualRefresh);
    feedback->addWidget(checkLogin,0,Qt::AlignRight);
    retrySend=symbolButton("retrySend","refresh","Retry send");
    retrySend->setToolTip("Retry the unchanged message in this conversation");
    retrySend->hide();
    connect(retrySend,&QPushButton::clicked,this,[this]{attemptSend(true);});
    feedback->addWidget(retrySend,0,Qt::AlignRight);
    main->addLayout(feedback);
    status();
    content=new ChatSurface;
    messages=box(content,false,{0,8,0,7},10);
    messages->addStretch(1);
    thread=scrolling(content);
    media=new Media(thread,session,this);
    lowMemory=preferences.value("lowMemory",false).toBool();
    media->pressureChanged=[this]{updateBudget();};
    media->budget=qBound(96,preferences.value("budgetMiB",160).toInt(),180);
    media->setEconomy(lowMemory);
    thread->viewport()->installEventFilter(this);
    main->addWidget(thread,1);
    emptyPanel=panel("welcome");
    auto intro=box(emptyPanel,false,{26,12,22,22},9);
    auto mark=label();mark->setObjectName("welcomeMark");
    mark->setPixmap(symbolIcon("hash",Qt::white).pixmap(32,32));
    mark->setFixedSize(58,58);mark->setAlignment(Qt::AlignCenter);
    intro->addWidget(mark);
    emptyTitle=label({},"welcomeTitle");emptyNote=label({},"hint",true);
    emptyTitle->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    intro->addWidget(emptyTitle);intro->addWidget(emptyNote);
    main->addWidget(emptyPanel);emptyPanel->hide();
    jump=new QPushButton;
    jump->setObjectName("jumpToLatest");
    jump->setIcon(symbolIcon("latest",Qt::white));jump->setIconSize({18,18});
    jump->setCursor(Qt::PointingHandCursor);
    jump->setFocusPolicy(Qt::TabFocus);
    connect(jump,&QPushButton::clicked,this,&Chat::bottom);
    jump->hide();
    auto jumpRow=box(nullptr,true,{0,2,12,0});
    jumpRow->addWidget(jump,0,Qt::AlignRight);main->addLayout(jumpRow);
    context=label({},"note",true);
    context->setContentsMargins(38,4,10,0);
    context->hide();
    auto attached=box(nullptr,true,{12,0,12,0},4);
    attachmentThumbnail=label();
    attachmentThumbnail->hide();
    attached->addWidget(attachmentThumbnail);
    attached->addWidget(context,1);
    attachmentsButton=tool({},"Review or remove attachments",20);
    attachmentsButton->setIcon(symbolIcon("paperclip"));attachmentsButton->hide();
    connect(attachmentsButton,&QToolButton::clicked,this,&Chat::attachmentMenu);
    attached->addWidget(attachmentsButton);
    progress=new QProgressBar;progress->setFixedHeight(19);progress->setMaximumWidth(220);progress->hide();
    cancelUpload=symbolButton("cancelUpload","close","Cancel upload");cancelUpload->hide();
    connect(cancelUpload,&QPushButton::clicked,this,[this]{auto job=jobs.value(channel);if(job) job->cancel();});
    attached->addWidget(progress);attached->addWidget(cancelUpload);
    main->addLayout(attached);
    mentionList=new QListWidget;
    mentionList->setFixedHeight(102);
    mentionList->setFocusPolicy(Qt::NoFocus);
    mentionList->setObjectName("mentions");
    mentionList->hide();
    main->addWidget(mentionList);
    compose=box(nullptr,true,{16,8,16,16},0);
    inputFrame=panel("inputFrame");
    auto inputs=box(inputFrame,true,{8,7,8,7},6);
    compose->addWidget(inputFrame);
    attach=tool({},"Attach a file",20);
    attach->setIcon(symbolIcon("plus"));attach->setIconSize({22,22});
    connect(attach,&QToolButton::clicked,this,[this]{
        auto paths=QFileDialog::getOpenFileNames(this,"Choose attachments",{},{},nullptr,QFileDialog::DontResolveSymlinks);
        if(!paths.isEmpty()) chooseFiles(paths);
    });
    inputs->addWidget(attach,0,Qt::AlignBottom);
    editor=new Composer;
    enableDrop();
    connect(editor,&QPlainTextEdit::textChanged,this,[this]{
        updateMentions();updateRetry();
    });
    connect(editor,&QPlainTextEdit::cursorPositionChanged,this,&Chat::updateMentions);
    connect(mentionList,&QListWidget::itemClicked,this,[this]{insertMention();});
    editor->complete=[this](QKeyEvent *e){
        if(mentionList->isHidden() || !mentionList->count()) return false;
        int k=e->key(),n=mentionList->count();
        if(k==Qt::Key_Escape) mentionList->hide();
        else if(k==Qt::Key_Return || k==Qt::Key_Enter || k==Qt::Key_Tab) insertMention();
        else if(k==Qt::Key_Up || k==Qt::Key_Down) mentionList->setCurrentRow((mentionList->currentRow()+(k==Qt::Key_Down?1:-1)+n)%n);
        else return false;
        return true;
    };
    editor->submit=[this]{send();};
    editor->cancel=[this]{cancel();};
    inputs->addWidget(editor,1);
    smile=tool({},"Insert emoji (Ctrl+E)",21);
    smile->setIcon(symbolIcon("smile"));smile->setIconSize({22,22});
    connect(smile,&QToolButton::clicked,this,[this]{
        emojiPicker(this,smile->mapToGlobal(QPoint()),[this](Obj emoji){
            editor->insertPlainText(emoji["name"].toString());editor->setFocus();
        });
    });
    inputs->addWidget(smile,0,Qt::AlignBottom);
    sendButton=tool({},"Send message · Enter",20);
    sendButton->setObjectName("sendMessage");sendButton->setIconSize({19,19});
    sendButton->setIcon(symbolIcon("send",Qt::white));
    connect(sendButton,&QToolButton::clicked,this,[this]{editor->submit();});
    inputs->addWidget(sendButton,0,Qt::AlignBottom);
    main->addLayout(compose);
    enable(false);

    auto profile=panel("profile");
    profile->setFixedHeight(65);
    auto userrow=profileBox=box(profile,true,{11,0,14,0},8);
    auto photo=avatar(me,35);
    connection=new QLabel(photo);
    connection->setGeometry(17,17,18,18);
    userrow->addWidget(photo);
    auto info=box();
    auto name=profileNameLabel=label(display(me),"name");
    name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    info->addWidget(name);
    auto disc=me["discriminator"].toString();
    QString tag=disc!="0" && !disc.isEmpty()?"#"+disc:"@"+me["username"].toString();
    profileTag="BOT  ·  "+tag;
    auto sub=profileSub=label(profileTag,"hint");
    sub->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    info->addWidget(sub);
    metrics=label({},"stamp");metrics->hide();
    info->addWidget(metrics);
    userrow->addLayout(info,1);
    settings=tool("settings","Session and settings",20);
    auto menu=new QMenu(settings);
    menu->addAction("Quick switch…\tCtrl+K",this,&Chat::quickSwitch);
    menu->addAction("Refresh messages",this,&Chat::manualRefresh);
    menu->addAction("Reload server list",this,&Chat::reload);
    setupExtras(menu);
    preferencesMenu(menu);
    if(session->nativeVoiceAvailable() || session->demo)voice=new VoiceController(this,side,main,menu);
    auto alerts=menu->addMenu("Notifications and tray");
    for(auto a:{desk.popups,desk.audio,desk.every,desk.minimise}) alerts->addAction(a);
    desk.navigate=[this](QString sid,QString cid){openAlert(sid,cid);};
    setupSystem(menu,alerts);
    alerts->addSeparator();
    alerts->addAction("Test notification",this,[this]{desk.alert("Test notification",true);});
    menu->addSeparator();
    menu->addAction(session->demo?"Exit preview":"Sign out bot",this,logout);
    settings->setMenu(menu);
    settings->setPopupMode(QToolButton::InstantPopup);
    userrow->addWidget(settings);
    side->addWidget(profile);
    auto shortcut=[this](QString keys,std::function<void()> action){
        connect(new QShortcut(QKeySequence(keys),this),&QShortcut::activated,this,action);
    };
    shortcut("Ctrl+P",[this]{showPins();});
    shortcut("Ctrl+E",[this]{smile->click();});
    shortcut("F5",[this]{manualRefresh();});
    shortcut("Ctrl+R",[this]{manualRefresh();});
    shortcut("Ctrl+K",[this]{quickSwitch();});
    shortcut("Ctrl+N",[this]{
        if(session->authPaused() || !buttons.contains("dm"))return;
        if(server!="dm")chooseServer("dm");
        hiddenSide=false;syncSidebar();recipientId->setFocus();recipientId->selectAll();
    });
    shortcut("Ctrl+L",logout);
    connect(bar(),&QScrollBar::rangeChanged,this,[this](int,int high){
        if(following && !restoring && !detached) bar()->setValue(high);
    });
    connect(bar(),&QScrollBar::valueChanged,this,[this](int pos){
        if(restoring || deferredTail) return;
        queueViewport();
        following=!detached && bar()->maximum()-pos<=12;
        if(following) {jump->hide();markRead();}
        if(pos<=20 && bar()->maximum()>0 && !following) loadOlder();
        else if(detached && pos>=bar()->maximum()-20) loadNewer();
    });
    poll.setSingleShot(true);
    poll.setTimerType(Qt::PreciseTimer);
    revisions.setTimerType(Qt::PreciseTimer);
    revisions.setInterval(xc::revision_ms);
    background.setSingleShot(true);
    connect(&poll,&QTimer::timeout,this,&Chat::updateMessages);
    connect(&revisions,&QTimer::timeout,this,[this]{revise();});
    connect(&background,&QTimer::timeout,this,&Chat::checkBackground);
    setCompact(qApp->property("compactOverride").toBool() || preferences.value("compactMode",false).toBool(),false);
    paintCounts();
    if(session->demo){
        for(const auto &entry:session->demo->directChannels()){
            const auto c=entry.toObject();
            const auto people=c.value("recipients").toArray();
            if(people.size()==1)rememberDm(id(c),people.first().toObject());
        }
    }
    if(!session->demo) {
        session->onAuthPaused=[this]{pauseSession();};
        background.start(6000);
        if(voice)voice->startShared();
    }
    reload();
}
void Chat::status(QString text) {
    if(!authMessage.isEmpty())text=authMessage;
    notice->setText(text);notice->setVisible(!text.isEmpty());
}
void Chat::pauseSession() {
    // Invalidate list and timeline callbacks before the failing request
    // completes. Keep the current view and the local draft intact.
    ++epoch;++listSerial;
    poll.stop();revisions.stop();background.stop();
    loading=restoring=revising=resuming=false;
    activity.poll={};activity.poll.failed(true,false);
    if(voice && voice->isEnabled())voice->rejectVoice("Voice stopped after a chat login error.");
    else if(voice && session->sharedGateway() && live){live=false;voice->shutDown();}
    rail->setEnabled(false);channels->setEnabled(false);directTools->setEnabled(false);
    editor->setReadOnly(true);attach->setEnabled(false);smile->setEnabled(false);
    retrySend->hide();mentionList->hide();
    if(!channel.isEmpty()&&!sending)editor->setEnabled(true);
    checkLogin->setVisible(session->canCheckLogin());
    authMessage=session->loginChanged()
        ?"Bot identity could not be confirmed. Chat and voice paused. Sign out to reconnect."
        :"Discord rejected a chat request (401). Refresh paused. F5 checks your login once.";
    status();updateConnection();
}
void Chat::manualRefresh() {
    if(!session->authPaused()){refresh();return;}
    if(!session->canCheckLogin())return;
    checkLogin->setEnabled(false);
    authMessage="Checking this account…";status();
    session->checkLogin([this](Response r){
        if(!r.ok()){
            if(!session->canCheckLogin()){
                checkLogin->hide();
                authMessage=r.unauthorized()?"Bot token rejected (401).":"Account could not be verified.";
                authMessage+=" Copy drafts before signing out.";
            }else{
                authMessage=r.error+" Refresh is paused.";
                checkLogin->setEnabled(true);
            }
            status();return;
        }
        authMessage.clear();checkLogin->hide();checkLogin->setEnabled(true);
        rail->setEnabled(true);channels->setEnabled(true);directTools->setEnabled(true);editor->setReadOnly(false);
        networkOk=true;updateConnection();status();
        background.start(6000);
        if(channel.isEmpty()&&server.isEmpty())reload();
        else refresh();
    });
}
void Chat::enable(bool on) {
    if(!on)emptyPanel->hide();
    sendButton->setEnabled(on&&!session->authPaused());
    editor->setEnabled(on);attach->setEnabled(on&&!session->authPaused());smile->setEnabled(on&&!session->authPaused());updateRetry();
}
void Chat::addServer(Obj guild) {
    bool dm=guild.isEmpty();
    auto sid=dm?QString("dm"):id(guild);
    if(buttons.contains(sid)) return;
    auto name=dm?QString("Direct Messages"):titleOf(guild);
    servers[sid]=name;
    if(!dm) serverOrder.append(sid);
    auto b=tool({},name);
    b->setObjectName("server");
    b->setFixedSize(72,56);
    b->setCheckable(true);
    b->setAutoExclusive(true);
    auto badge=label({},"badge");
    badge->setParent(b);
    badge->setGeometry(47,40,30,18);
    badge->setAlignment(Qt::AlignCenter);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents);
    badge->hide();
    if(dm) {
        b->setAccessibleName("Direct Messages");
        b->setToolTip("Direct Messages · Ctrl+N to open by user ID");
        b->setIcon(symbolIcon("inbox",QColor("#bdcaff")));
        b->setIconSize({53,53});
    } else media->avatar(b,guild,53,true);
    sizeServer(b);
    buttons[sid]=b;
    if(!dm) {
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b,&QWidget::customContextMenuRequested,b,[this,b,sid](QPoint point){
            auto menu=new QMenu(b);menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(favourite(sid,{})?"Remove favourite":"Favourite server",this,[this,sid]{toggleFavourite(sid,{});});
            menu->popup(b->mapToGlobal(point));
        });
    }
    connect(b,&QToolButton::clicked,this,[this,sid]{chooseServer(sid);});
    icons->addWidget(b);
}
void Chat::listFailed(const Response &r,QString sid,QString requested) {
    const auto msg=r.ok()?QString("Invalid conversation list."):r.error;
    if(!r.ok() && r.kind!="retry") {
        status(msg+" Auto-refresh paused. F5 to retry.");return;
    }
    int &delay=sid.isEmpty()?serverBackoff:channelBackoff;
    delay=xc::retry_ms(delay);
    if(!session->delay()) networkOk=false;
    updateConnection();
    status(msg+" Retrying automatically.");
    const auto generation=listSerial;
    const int key=epoch;
    QTimer::singleShot(qMax(delay,session->delay()),this,[=]{
        if(generation!=listSerial || key!=epoch) return;
        if(sid.isEmpty()) reload();
        else if(server==sid && channel.isEmpty()) chooseServer(sid,requested);
    });
}
void Chat::reload() {
    if(session->authPaused())return;
    serverPage(++listSerial,epoch,{},{});
}
void Chat::serverPage(int serial,int key,QString after,Rows collected) {
    QString path="/users/@me/guilds?limit=200";
    if(!after.isEmpty())path+="&after="+after;
    session->call(path,[this,serial,key,after,collected=std::move(collected)](Response r) mutable {
        if(serial!=listSerial || key!=epoch) return;
        if(!r.ok() || !r.data.isArray()) {listFailed(r);return;}
        const auto page=r.data.toArray();
        if(page.size()>200 || collected.size()+page.size()>4096){
            status("Server list exceeds the supported size. Reload the server list to retry.");return;
        }
        QString cursor=after;
        for(const auto &item:page){
            auto guild=item.toObject();
            if(!validId(id(guild)))continue;
            if(cursor.isEmpty() || earlier(cursor,id(guild)))cursor=id(guild);
            collected.append(guild);
        }
        if(page.size()==200){
            if(cursor==after){status("Server list did not advance. Reload the server list to retry.");return;}
            serverPage(serial,key,cursor,std::move(collected));return;
        }
        // Commit the snapshot only once every page has arrived. addServer
        // ignores duplicate IDs if membership changed during pagination.
        serverBackoff=0;networkOk=true;updateConnection();
        for(auto b:buttons) {icons->removeWidget(b);b->hide();b->deleteLater();}
        buttons.clear();servers.clear();serverOrder.clear();
        addServer({});
        QString first;
        for(const auto &g:std::as_const(collected)) {
            if(g["name"].toString().isEmpty()) continue;
            if(first.isEmpty()) first=id(g);
            addServer(g);
        }
        std::vector<std::string> stale;
        for(const auto &pair:destinations.items())
            if(!servers.contains(pair.second.server)) stale.push_back(pair.first);
        for(const auto &key:stale) destinations.erase(key);
        arrangeServers();
        const bool keep=servers.contains(server) && !(server=="dm" && directChats.isEmpty() && !first.isEmpty());
        if(first.isEmpty())first="dm";
        chooseServer(keep?server:first,keep?channel:QString());
    });
}
void Chat::leaveChannel() {
    savePlace();
    cachePage();
    resuming=false;
    ++epoch;
    poll.stop();revisions.stop();
    media->stop();
    resetView();
    activity.poll={};
    loading=revising=detached=restoring=older=false;
    following=true;
    latest.clear();
    if(!channel.isEmpty()) {
        if(!editor->toPlainText().isEmpty() || !reply.isEmpty() || !files.isEmpty()) {
            if(drafts.size()>=128) drafts.erase(drafts.begin());
            drafts[channel]=draft();
        } else drafts.remove(channel);
    }
    channel.clear();topicLabel->clear();emptyPanel->hide();editor->setPlaceholderText("Message");
    sending=false;showTransfer();
    selectedMentions.clear();
    editor->clear();cancel();enable(false);
    jump->hide();
    render({});
}
void Chat::chooseServer(QString sid,QString requested) {
    if(session->authPaused()||!buttons.contains(sid)) return;
    if(server!=sid) channelBackoff=0;
    leaveChannel();
    server=sid;
    if(voice) voice->catalogue(sid,{});
    updateMuteMenu();
    buttons[sid]->setChecked(true);
    const bool dm=sid=="dm";
    directTools->setVisible(dm);
    channels->setAccessibleName(dm?"Direct messages":"Text channels");
    symbol->setPixmap(symbolIcon(dm?"inbox":"hash").pixmap(23,23));
    emptyPanel->findChild<QLabel*>("welcomeMark")->setPixmap(symbolIcon(dm?"inbox":"hash",Qt::white).pixmap(32,32));
    serverName->setText(servers[sid]);
    syncSidebar();
    serverName->setToolTip(servers[sid].toHtmlEscaped());
    heading->setText(sid=="dm"?"Direct Messages":"Choose a channel");
    channelItems.clear();channels->clear();nextDmOrder=starredDms=0;status("Loading…");
    if(dm){showInbox(requested);return;}
    int key=epoch;
    session->call(channelRoute(sid),[=](Response r){
        if(key!=epoch) return;
        if(!r.ok() || !r.data.isArray()) {listFailed(r,sid,requested);return;}
        channelBackoff=0;networkOk=true;updateConnection();status();
        fillChannels(r.data.toArray(),requested);
    });
}
void Chat::index(const QString &sid,const Obj &c) {
    const auto cid=id(c),name=titleOf(c);
    const auto key=cid.toStdString();
    // A background refresh of the same DM must not reorder Quick Switch or
    // force it to rebuild the whole search catalogue on the next keystroke.
    auto prior=destinations.get(key);
    if(prior && prior->server==sid && prior->name==name) return;
    ++searchRevision;
    destinations.put(key,{sid,cid,name});
}
void Chat::addChannel(Obj c,bool first) {
    const auto cid=id(c);
    if(channelItems.contains(cid)) return;
    const auto name=titleOf(c);
    const auto users=c.value("recipients").toArray();
    const auto peer=server=="dm" && users.size()==1?id(users.first().toObject()):QString();
    auto item=new QListWidgetItem(peer.isEmpty()?channelIcon:QIcon(circle(22,name,peer))," "+name);
    channelItems.insert(cid,item);
    item->setData(Qt::UserRole,c);
    if(server=="dm") item->setData(Qt::UserRole+3,first?--nextDmOrder:channels->count());
    item->setToolTip(name.toHtmlEscaped()+(peer.isEmpty()?QString():" · "+peer));
    item->setSizeHint({0,compactMode?26:33});
    ++searchRevision;
    destinations.put(cid.toStdString(),{server,cid,name});
    if(first) {
        const bool starred=server=="dm" && favourite(server,cid);
        channels->insertItem(starred?0:starredDms,item);
        if(starred) ++starredDms;
    } else channels->addItem(item);
}
void Chat::fillChannels(Array data,QString requested) {
    if(voice) voice->catalogue(server,data);
    QHash<QString,Obj> categories;
    QHash<QString,Rows> groups;
    QStringList order;
    QSet<QString> seen;
    for(auto v:data) {
        auto c=v.toObject();
        if(!validId(id(c)) || seen.contains(id(c)) || seen.size()>=4096) continue;
        seen.insert(id(c));
        int t=c["type"].toInt(-1);
        if(t==4) categories[id(c)]=c;
        if(!(t==0 || t==5 || t==10 || t==11 || t==12) || directChats.contains(id(c))) continue;
        auto p=c["parent_id"].toString();
        if(!groups.contains(p)) order<<p;
        groups[p]<<c;
        activity.observe(server.toStdString(),id(c).toStdString(),c["last_message_id"].toString().toStdString(),!session->demo && !live && id(c)!=requested);
    }
    activity.listed(server.toStdString());
    auto pos=[](const Obj &c){return c["position"].toInt(-1);};
    std::stable_sort(order.begin(),order.end(),[&](auto &a,auto &b){return pos(categories.value(a))<pos(categories.value(b));});
    int first=-1,preferred=-1;
    for(auto p:order) {
        if(categories.contains(p)) {
            auto h=new QListWidgetItem(symbolIcon(folded.contains(p)?"right":"down"),
                                       titleOf(categories[p]).toUpper(),channels);
            h->setFlags(Qt::ItemIsEnabled);
            h->setData(Qt::UserRole+7,p);
            h->setToolTip("Collapse or expand "+titleOf(categories[p]).toHtmlEscaped());
            auto font=h->font();font.setPixelSize(11);font.setBold(true);h->setFont(font);
            h->setForeground(QColor("#afb5c2"));
            h->setSizeHint({0,compactMode?26:33});
        }
        auto &group=groups[p];
        std::stable_sort(group.begin(),group.end(),[&](auto &a,auto &b){return pos(a)<pos(b);});
        for(auto c:group) {
            if(first<0) first=channels->count();
            if(id(c)==requested || (requested.isEmpty() && session->demo && id(c)==session->demo->initial)) preferred=channels->count();
            addChannel(c);
            if(folded.contains(p))channelItems[id(c)]->setHidden(true);
        }
    }
    paintCounts();
    if(!requested.isEmpty() && preferred<0) status("This conversation is no longer available.");
    else if(first>=0) channels->setCurrentRow(preferred>=0?preferred:first);
    else status("No text channels available. Voice channels appear in the sidebar.");
}
void Chat::collapseSection(QListWidgetItem *header){
    const auto category=header->data(Qt::UserRole+7).toString();
    if(category.isEmpty())return;
    const bool hide=!folded.contains(category);
    if(hide)folded.insert(category);else folded.remove(category);
    header->setIcon(symbolIcon(hide?"right":"down"));
    for(int i=channels->row(header)+1;i<channels->count();++i){
        auto row=channels->item(i);
        if(row->data(Qt::UserRole+7).isValid())break;
        row->setHidden(hide && id(row->data(Qt::UserRole).toJsonObject())!=channel);
    }
    if(auto current=channelItems.value(channel)){
        QSignalBlocker block(channels);channels->setCurrentItem(current);
    }
}
void Chat::channelWelcome(){
    if(!emptyPanel)return;
    bool on=!channel.isEmpty() && rows.isEmpty() && !detached && editor->isEnabled() && !session->authPaused();
    emptyPanel->setVisible(on);
    if(on){
        emptyTitle->setText(server=="dm"?"Direct messages with "+heading->text():"Welcome to #"+heading->text());
        emptyNote->setText(server=="dm"?"This conversation has no messages yet.":"No messages to show in this channel.");
    }
}
void Chat::chooseChannel(QListWidgetItem *item) {
    if(!item||session->authPaused()) return;
    auto c=item->data(Qt::UserRole).toJsonObject();
    if(!validId(id(c))) return;
    if(auto old=channelItems.value(channel)){
        if(old!=item && folded.contains(old->data(Qt::UserRole).toJsonObject()["parent_id"].toString()))
            old->setHidden(true);
    }
    item->setHidden(false);
    leaveChannel();
    channel=id(c);
    QTimer::singleShot(0,this,[this,active=channel]{
        if(active==channel)if(auto current=channelItems.value(active))
            channels->scrollToItem(current,QAbstractItemView::EnsureVisible);
    });
    if(voice) voice->selected();
    if(autoFold && !hiddenSide) {hiddenSide=true;syncSidebar();}
    updateMuteMenu();
    heading->setText(titleOf(c));heading->setToolTip(titleOf(c).toHtmlEscaped());
    const auto topic=server=="dm"?"User ID "+id(c.value("recipients").toArray().first().toObject())
                                 :c["topic"].toString().simplified().left(512);
    topicLabel->setText(topic.isEmpty()?QString():"  │   "+topic);
    topicLabel->setToolTip(topic.toHtmlEscaped());
    editor->setPlaceholderText((server=="dm"?"Message @":"Message #")+titleOf(c));
    auto draft=drafts.take(channel);
    selectedMentions=draft.mentions;
    editor->setPlainText(draft.text);
    files=draft.files;reply=draft.reply;updateContext();
    sending=jobs.contains(channel);
    returnPending=sending;
    showTransfer();
    bool cached=restorePage();
    if(sending) {returnPending=!cached;enable(false);status(jobs.value(channel)->label);}
    else if(!cached) refresh();
    else if(!session->demo) {schedule();updateMessages();}
    if(cached && failures.contains(channel)) status(failures.take(channel));
}
void Chat::switchTo(QString sid,QString cid) {
    if(session->authPaused()||!buttons.contains(sid)) return;
    if(sid==server && !cid.isEmpty()) {
        if(auto item=channelItems.value(cid)) {
            channels->setCurrentItem(item);editor->setFocus();return;
        }
    }
    chooseServer(sid,cid);
}
void Chat::quickSwitch() {
    auto d=new QDialog(this);
    d->setWindowTitle("Quick switch");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->resize(470,390);
    auto layout=box(d,false,{14,14,14,14},9);
    auto filter=new Search;
    filter->setPlaceholderText("Search servers, channels and DMs");
    auto choices=filter->choices=new QListWidget;
    layout->addWidget(filter);
    layout->addWidget(choices);
    choices->setUniformItemSizes(true);
    struct Candidate {
        Destination dest;
        QString line,foldedLine,foldedName;
        QChar prefix;
        int rank;
    };
    // These strings, ranks and preference lookups are shared across keystrokes
    // in this dialog only. Incoming messages or new destinations invalidate them.
    auto update=[this,choices,revision=quint64(0),catalog=QVector<Candidate>(),
                 matches=QVector<int>(),previous=QString()](QString query) mutable {
        if(revision!=searchRevision) {
            previous.clear();
            revision=searchRevision;
            catalog.clear();
            catalog.reserve(servers.size()+int(destinations.items().size()));
            auto add=[&](Destination dest){
                const auto &sid=dest.server,&cid=dest.channel;
                QString marker=cid.isEmpty()?"":sid=="dm"?"@":"#";
                auto line=marker+dest.name+"   ·   "+(cid.isEmpty()?(sid=="dm"?"Inbox":"Server"):servers.value(sid));
                const auto folded=line.toCaseFolded();
                const auto unread=activity.unread.get(cid.toStdString());
                if(unread) line+=QString("   ·   %1 unread").arg(unread->n);
                int rank=4*!unread+2*(sid!=server)+cid.isEmpty();
                if(favourite(sid,cid)) line.prepend("★  ");else rank+=16;
                catalog.append(Candidate{dest,line,folded,dest.name.toCaseFolded(),marker.isEmpty()?QChar():marker.at(0),rank});
            };
            for(auto it=servers.cbegin();it!=servers.cend();++it) add({it.key(),{},it.value()});
            const auto &recent=destinations.items();
            for(auto it=recent.rbegin();it!=recent.rend();++it) add(it->second);
        }
        query=query.simplified().toCaseFolded();
        QChar prefix;
        if(query.startsWith('@') || query.startsWith('#')) prefix=query.at(0);
        const auto terms=query.mid(prefix.isNull()?0:1).split(' ',Qt::SkipEmptyParts);
        const auto first=terms.value(0);
        // Keep stable input order at each possible rank, bounded by the 40 displayed results.
        QVector<const Candidate*> ranks[32];
        // An extended query can only narrow the previous candidates. Retain
        // all matches, including those below the display limit. Backspacing,
        // replacing text or updating the catalogue always starts a fresh scan.
        const bool refine=!previous.isEmpty() && query.startsWith(previous);
        const int candidates=refine?matches.size():catalog.size();
        if(!refine) {matches.clear();matches.reserve(catalog.size());}
        int kept=0;
        for(int i=0;i<candidates;++i) {
            const int pos=refine?matches.at(i):i;
            const auto &candidate=catalog.at(pos);
            if(!prefix.isNull() && candidate.prefix!=prefix) continue;
            if(!std::all_of(terms.cbegin(),terms.cend(),[&](const QString &word){return candidate.foldedLine.contains(word);})) continue;
            if(refine) matches[kept++]=pos; else matches.append(pos);
            auto &group=ranks[candidate.rank+8*!candidate.foldedName.startsWith(first)];
            if(group.size()<40) group.append(&candidate);
        }
        if(refine) matches.resize(kept);
        previous=query;
        int shown=0;
        for(const auto &group:ranks) {
            for(const auto entry:group) {
                auto item=choices->item(shown++);
                if(!item) {item=new QListWidgetItem(choices);item->setSizeHint({0,30});}
                item->setText(entry->line);
                item->setData(Qt::UserRole,entry->dest.server);item->setData(Qt::UserRole+1,entry->dest.channel);
                if(shown==40) break;
            }
            if(shown==40) break;
        }
        while(choices->count()>shown) delete choices->takeItem(choices->count()-1);
        if(shown) choices->setCurrentRow(0);
    };
    auto accept=[=]{
        auto item=choices->currentItem();
        if(!item) return;
        auto sid=item->data(Qt::UserRole).toString(),cid=item->data(Qt::UserRole+1).toString();
        d->accept();switchTo(sid,cid);
    };
    update({});
    connect(filter,&QLineEdit::textChanged,d,std::move(update));
    connect(filter,&QLineEdit::returnPressed,d,accept);
    connect(choices,&QListWidget::itemActivated,d,accept);
    connect(choices,&QListWidget::itemClicked,d,accept);
    d->open();filter->setFocus();
}
