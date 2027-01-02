// SPDX-License-Identifier: GPL-3.0-only
#include "window.hpp"
#include "profile.hpp"
#include "voice/controller.hpp"

void setTheme(QString name,QString accent) {
    QFile f(rootPath()+"/theme.qss");
    if(!f.open(QIODevice::ReadOnly)) return;
    auto css=QString::fromUtf8(f.readAll());
    css.replace("__CHECK_ICON__","\""+rootPath()+"/check.svg\"");
    if(name=="Midnight") {
        css.replace("#36393e","#151924").replace("#2f3136","#10141e")
            .replace("#202225","#090c14").replace("#292b2f","#111520")
            .replace("#40444b","#212939").replace("#41454c","#263349");
    } else if(name=="Charcoal") {
        css.replace("#36393e","#191919").replace("#2f3136","#121212")
            .replace("#202225","#050505").replace("#292b2f","#101010")
            .replace("#40444b","#292929").replace("#41454c","#393939");
    }
    QColor a(accent);
    if(!a.isValid()) a=QColor("#5865f2");
    if(a.name()!="#5865f2") {
        css.replace("#5865f2",a.name()).replace("#6975fa",a.lighter(120).name())
           .replace("#4752c4",a.darker(116).name()).replace("#426aa6",a.darker(130).name())
           .replace("#8292ff",a.lighter(125).name()).replace("#afc8ff",a.lighter(140).name())
           .replace("#394267",a.darker(180).name());
        css+="QToolButton#server:checked{border-left-color:"+a.name()+";}"
             "QPushButton#submit:enabled{color:"+QString(a.lightness()>155?"#111111":"#ffffff")+";}";
    }
    css.replace("__ACCENT__",a.name());
    int size=qBound(11,QSettings("XisCord","XisCord").value("fontPx",14).toInt(),22);
    css+="QLabel#body,QPlainTextEdit#composer{font-size:"+QString::number(size)+"px;}";
    qApp->setStyleSheet(css);
}
void Chat::appearance() {
    auto d=new QDialog(this);
    d->setWindowTitle("Appearance");
    d->setAttribute(Qt::WA_DeleteOnClose);
    auto layout=box(d,false,{18,16,18,16},10);
    auto compact=new QCheckBox("Compact mode");
    compact->setObjectName("compactMode");
    compact->setToolTip("Narrow sidebars, smaller avatars and less space between messages");
    const bool initial=compactMode;
    compact->setChecked(initial);layout->addWidget(compact);
    connect(compact,&QCheckBox::toggled,d,[this](bool on){setCompact(on,false);});
    connect(d,&QDialog::rejected,this,[this,initial]{setCompact(initial,false);});
    layout->addWidget(label("Theme","name"));
    auto theme=new QComboBox;
    theme->addItems({"Classic","Midnight","Charcoal"});
    theme->setCurrentText(preferences.value("theme","Classic").toString());
    layout->addWidget(theme);
    auto font=new QComboBox,scale=new QComboBox;
    for(int n:{11,12,13,14,15,16,18,20,22}) font->addItem(QString("%1 px").arg(n),n);
    for(int n:{80,90,100,110,125,150,175,200}) scale->addItem(QString("%1%").arg(n),n);
    font->setCurrentIndex(font->findData(preferences.value("fontPx",14).toInt()));
    scale->setCurrentIndex(scale->findData(interfaceScale()));
    layout->addWidget(label("Chat text size","name"));layout->addWidget(font);
    layout->addWidget(label("Interface scale · restart to apply","name"));layout->addWidget(scale);
    auto choose=new QPushButton;
    auto color=[choose](QColor c){
        if(!c.isValid()) c=QColor("#5865f2");
        choose->setProperty("accent",c.name());
        choose->setStyleSheet("background:"+c.name()+";color:"+QString(c.lightness()>155?"#111111":"#ffffff")+";");
        choose->setText("Accent colour   "+c.name().toUpper());
    };
    color(QColor(preferences.value("accent","#5865f2").toString()));
    connect(choose,&QPushButton::clicked,d,[=]{
        auto c=QColorDialog::getColor(QColor(choose->property("accent").toString()),d,"Choose accent colour");
        if(c.isValid()) color(c);
    });
    layout->addWidget(choose);
    auto actions=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel|QDialogButtonBox::RestoreDefaults);
    connect(actions->button(QDialogButtonBox::RestoreDefaults),&QPushButton::clicked,d,[=]{
        compact->setChecked(false);
        font->setCurrentIndex(font->findData(14));scale->setCurrentIndex(scale->findData(100));
        theme->setCurrentIndex(0);color(QColor("#5865f2"));
    });
    connect(actions,&QDialogButtonBox::accepted,d,[=]{
        if(compact->isChecked()!=initial) setCompact(compact->isChecked(),true);
        QString accent=choose->property("accent").toString();
        preferences.setValue("theme",theme->currentText());
        preferences.setValue("accent",accent);
        preferences.setValue("fontPx",font->currentData());
        auto &saved=botOptions();
        saved.setValue("uiScale",scale->currentData());
        if(saved.status()!=QSettings::NoError)status("Could not save interface scale for next launch.");
        setTheme(theme->currentText(),accent);
        heights.clear();queueViewport();
        d->accept();
    });
    connect(actions,&QDialogButtonBox::rejected,d,&QDialog::reject);
    layout->addWidget(actions);
    d->open();
}
static QString muteKey(QString uid,QString sid,QString cid) {
    return "muted/"+uid+"/"+(cid.isEmpty()?"server/"+sid:"conversation/"+cid);
}
bool Chat::muted(QString sid,QString cid) const {
    return (sid!="dm" && preferences.value(muteKey(id(me),sid,{}),false).toBool()) ||
           (!cid.isEmpty() && preferences.value(muteKey(id(me),sid,cid),false).toBool());
}
void Chat::setMuted(QString sid,QString cid,bool value) {
    if(cid.isEmpty() && (sid.isEmpty() || sid=="dm")) return;
    auto key=muteKey(id(me),sid,cid);
    if(value) preferences.setValue(key,true);
    else preferences.remove(key);
    updateMuteMenu();
}
void Chat::updateMuteMenu() {
    if(starServer) {
        starServer->setVisible(server!="dm" && !server.isEmpty());
        starServer->setChecked(favourite(server,{}));
        starChannel->setEnabled(!channel.isEmpty());
        starChannel->setChecked(favourite(server,channel));
        starChannel->setText(server=="dm"?"Favourite this DM":"Favourite this channel");
        pinButton->setEnabled(!channel.isEmpty());
    }
    if(!muteServer) return;
    muteServer->setVisible(server!="dm" && !server.isEmpty());
    muteServer->setChecked(muted(server));
    muteChannel->setEnabled(!channel.isEmpty());
    muteChannel->setText(server=="dm"?"Mute this DM":"Mute this channel");
    muteChannel->setChecked(preferences.value(muteKey(id(me),server,channel),false).toBool());
}
void Chat::preferencesMenu(QMenu *menu) {
    menu->addAction("Find in loaded messages…\tCtrl+F",this,[this]{findPanel->show();findText->setFocus();findText->selectAll();findMessages(true);});
    menu->addAction("Appearance…",this,&Chat::appearance);
    compactAction=menu->addAction("Compact mode");
    compactAction->setCheckable(true);
    connect(compactAction,&QAction::triggered,this,[this](bool on){setCompact(on,true);});
    economy=menu->addAction("Low-memory mode");
    economy->setCheckable(true); economy->setChecked(lowMemory);
    connect(economy,&QAction::triggered,this,&Chat::setLowMemory);
    muteServer=menu->addAction("Mute this server");
    muteChannel=menu->addAction("Mute this channel");
    for(auto a:{muteServer,muteChannel}) a->setCheckable(true);
    connect(muteServer,&QAction::triggered,this,[this](bool on){setMuted(server,{},on);});
    connect(muteChannel,&QAction::triggered,this,[this](bool on){setMuted(server,channel,on);});
    updateMuteMenu();
}
void Chat::setLowMemory(bool enabled) {
    if(lowMemory==enabled) return;
    lowMemory=enabled;
    clearPages();
    preferences.setValue("lowMemory",enabled);
    economy->setChecked(enabled);
    media->setEconomy(enabled);
    if(voice)voice->selected();
    auto next=rows;
    if(next.size()>rowLimit()) {
        auto ids=visibleIds();
        int start=next.size()-rowLimit();
        if(!following && !ids.isEmpty()) {
            for(int i=0;i<next.size();++i) if(id(next[i])==ids.first()) {start=qBound(0,i-8,start);break;}
        }
        if(start+rowLimit()<next.size()) {detached=true;showJump();}
        if(start>0) older=true;
        next=next.mid(start,rowLimit());
    }
    for(auto widget:rendered) widget->setProperty("rebuild",true);
    heights.clear();render(next,!following);updateContext();
    status(enabled?"Low-memory mode · 50 messages · previews off":"");
}
void Chat::setupFind(QBoxLayout *layout) {
    findPanel=panel("find");
    auto row=box(findPanel,true,{15,1,16,6},5);
    findText=new QLineEdit;
    findText->setPlaceholderText("Find in loaded messages");
    findText->setClearButtonEnabled(true);
    findCount=label({},"hint");
    row->addWidget(findText,1);row->addWidget(findCount);
    auto prev=tool({},"Previous result"),next=tool({},"Next result"),close=tool({},"Close search");
    prev->setIcon(symbolIcon("up"));next->setIcon(symbolIcon("down"));close->setIcon(symbolIcon("close"));
    next->setToolTip("Next result · Enter");close->setToolTip("Close search · Esc");
    for(auto b:{prev,next,close}) row->addWidget(b);
    layout->addWidget(findPanel);findPanel->hide();
    auto hide=[this]{findPanel->hide();searchLines.clear();highlight({});editor->setFocus();};
    connect(close,&QToolButton::clicked,this,hide);
    auto esc=new QShortcut(QKeySequence("Esc"),findPanel);esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc,&QShortcut::activated,this,hide);
    connect(new QShortcut(QKeySequence("Ctrl+F"),this),&QShortcut::activated,this,[this]{
        findPanel->show();findText->setFocus();findText->selectAll();findMessages(true);
    });
    connect(findText,&QLineEdit::textChanged,this,[this]{findMessages(true);});
    connect(findText,&QLineEdit::returnPressed,this,[this]{selectMatch(1);});
    connect(prev,&QToolButton::clicked,this,[this]{selectMatch(-1);});
    connect(next,&QToolButton::clicked,this,[this]{selectMatch(1);});
}
void Chat::findMessages(bool navigate) {
    auto query=findText->text().trimmed();
    auto old=matches.value(matchPosition);
    matches.clear();matchPosition=-1;
    // Cache only the searchable projection of this page while Find is open.
    // Keep a bounded prefix, scanning any excess directly without eviction churn.
    const bool cache=!query.isEmpty() && findPanel->isVisible() && !lowMemory && !media->conserving;
    if(!cache)searchLines.clear();
    if(cache && searchLines.isEmpty()) {
        int remaining=128*1024; // UTF-16 code units
        searchLines.reserve(rows.size());
        for(const auto &m:std::as_const(rows)){
            SearchLine line{id(m),display(m["author"].toObject()),searchableText(m["content"].toString()),{}};
            line.labels=emojiLabels(line.text);
            if(line.labels==line.text)line.labels.clear();
            remaining-=line.mid.size()+line.author.size()+line.text.size()+line.labels.size();
            if(remaining<0)break;
            searchLines.append(std::move(line));
        }
    }
    for(const auto &line:std::as_const(searchLines)) {
        if(line.text.contains(query,Qt::CaseInsensitive) || line.author.contains(query,Qt::CaseInsensitive) ||
           line.labels.contains(query,Qt::CaseInsensitive))matches<<line.mid;
    }
    if(!query.isEmpty())for(int i=searchLines.size();i<rows.size();++i){
        const auto &m=rows.at(i);
        const auto text=searchableText(m["content"].toString());
        if(text.contains(query,Qt::CaseInsensitive) || display(m["author"].toObject()).contains(query,Qt::CaseInsensitive)){
            matches<<id(m);continue;
        }
        const auto labels=emojiLabels(text);
        if(labels!=text && labels.contains(query,Qt::CaseInsensitive))matches<<id(m);
    }
    if(matches.isEmpty()) {
        findCount->setText(query.isEmpty()?"":"No results");
        if(navigate || (!old.isEmpty() && highlighted==old)) highlight({});
        return;
    }
    matchPosition=navigate?0:qMax(0,matches.indexOf(old));
    findCount->setText(QString("%1 / %2").arg(matchPosition+1).arg(matches.size()));
    if(navigate) goToLoaded(matches.first());
    else if(!old.isEmpty() && highlighted==old && matches.at(matchPosition)!=old) highlight(matches.at(matchPosition));
}
void Chat::selectMatch(int step) {
    if(matches.isEmpty()) return;
    matchPosition=(matchPosition+step+matches.size())%matches.size();
    findCount->setText(QString("%1 / %2").arg(matchPosition+1).arg(matches.size()));
    goToLoaded(matches[matchPosition]);
}

bool Composer::canInsertFromMimeData(const QMimeData *m) const {
    return m && (m->hasImage() || m->hasUrls() || QPlainTextEdit::canInsertFromMimeData(m));
}
void Composer::insertFromMimeData(const QMimeData *m) {
    if(m && handlePaste && handlePaste(m)) return;
    QPlainTextEdit::insertFromMimeData(m);
}
static bool supportsAttachment(const QMimeData *m) {
    return m && (m->hasImage() || (m->hasUrls() && !m->urls().isEmpty() && m->urls().first().isLocalFile()));
}
void Chat::enableDrop() {
    setAcceptDrops(true);
    editor->handlePaste=[this](const QMimeData *m){return attachMime(m);};
}
void Chat::dragEnterEvent(QDragEnterEvent *event) {
    if(editor->isEnabled() && supportsAttachment(event->mimeData())) event->acceptProposedAction();
}
void Chat::dropEvent(QDropEvent *event) {
    if(editor->isEnabled() && attachMime(event->mimeData())) event->acceptProposedAction();
}
bool Chat::attachMime(const QMimeData *m) {
    if(!supportsAttachment(m) || !editor->isEnabled()) return false;
    if(m->hasUrls() && !m->urls().isEmpty() && m->urls().first().isLocalFile()) {
        QStringList paths;
        for(const auto &url:m->urls()) {
            if(!url.isLocalFile()) {status("Choose local files only.");return true;}
            paths<<url.toLocalFile();
        }
        chooseFiles(paths);
        return true;
    }
    if(media->underPressure()) {status("Memory is low. Attach an image from disk instead.");return true;}
    auto image=qvariant_cast<QImage>(m->imageData());
    if(image.isNull()) image=qvariant_cast<QPixmap>(m->imageData()).toImage();
    if(image.isNull() || qint64(image.width())*image.height()>12000000) {
        status("Paste an image of up to 12 megapixels.");return true;
    }
    QTemporaryFile tmp(QDir::tempPath()+"/xiscord-XXXXXX.png");
    if(!tmp.open() || !image.save(&tmp,"PNG") || !tmp.flush() || tmp.size()>Attachment::limit) {
        status("Cannot attach this image. The upload limit is 10 MiB.");return true;
    }
    chooseFiles({tmp.fileName()},&tmp);
    return true;
}
