// SPDX-License-Identifier: GPL-3.0-only
#include "window.hpp"
#include <QtWidgets/qwidgetaction.h>
#include "voice/controller.hpp"
#include "profile.hpp"
#include "version.hpp"
#include "diagnostics.hpp"
#include <sys/stat.h>
#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
void configure(QApplication &app) {
#ifdef __GLIBC__
    // Keep multi-megabyte decoder scratch buffers out of long-lived heaps.
    // Respect explicit allocator tuning supplied by the desktop or user.
    if(!qEnvironmentVariableIsSet("MALLOC_MMAP_THRESHOLD_") &&
       !qEnvironmentVariableIsSet("MALLOC_TRIM_THRESHOLD_") &&
       !qgetenv("GLIBC_TUNABLES").contains("glibc.malloc."))
        ::mallopt(M_MMAP_THRESHOLD,512*1024);
#endif
    app.setApplicationName("XisCord");
    app.setApplicationVersion(xiscordVersion);
    app.setDesktopFileName("xiscord");
    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(rootPath()+"/xiscord.svg"));
    QSettings settings("XisCord","XisCord");
    setTheme(settings.value("theme","Classic").toString(),settings.value("accent","#5865f2").toString());
    QThreadPool::globalInstance()->setMaxThreadCount(3);
    QPixmapCache::setCacheLimit(4096);
}
namespace {
using botstore::Mode;
QLineEdit *passwordField(QString name){
    auto field=new QLineEdit;
    field->setObjectName(name);
    field->setEchoMode(QLineEdit::Password);
    field->setInputMethodHints(Qt::ImhHiddenText|Qt::ImhSensitiveData|Qt::ImhNoPredictiveText);
    field->setDragEnabled(false);field->setAcceptDrops(false);
    field->setMaxLength(4096);
    return field;
}
struct Operation {
    QString id,message,error;
    Mode mode=Mode::Unknown;
    botstore::Action action;
    QByteArray pass,raw;
    ~Operation(){botstore::wipe(pass);botstore::wipe(raw);}
};
using JobPtr=std::shared_ptr<Operation>;
void perform(Window *window,botstore::Store store,JobPtr job,std::function<void()> finish){
    QThreadPool::globalInstance()->start(QRunnable::create([store,job,finish,self=QPointer<Window>(window)]{
        try{
            using A=botstore::Action;
            if(job->action==A::Load)job->raw=store.unlock(job->id,job->mode,job->pass);
            else if(job->action==A::Store)job->message=store.save(job->id,job->raw,job->mode,job->pass);
            else job->message=store.forget(job->id);
        }catch(const botstore::Error &e){job->error=e.message;}
        catch(...){job->error="Could not access encrypted bot storage.";}
        botstore::wipe(job->pass);
        if(job->action!=botstore::Action::Load)botstore::wipe(job->raw);
        QTimer::singleShot(0,qApp,[finish,self]{if(self)finish();});
    }));
}
class SaveDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool pending=false;
    void reject() override {if(!pending)QDialog::reject();}
    void closeEvent(QCloseEvent *e) override {if(pending)e->ignore();else QDialog::closeEvent(e);}
};
}
Window::Window() {
    setObjectName("root");
    layoutBox=box(this);
    login=panel("login");
    layoutBox->addWidget(login);
    auto form=box(login,false,{34,23,34,22},8);
    logo=label();
    logo->setPixmap(windowIcon().pixmap(96,96));
    form->addWidget(logo,0,Qt::AlignHCenter);
    form->addWidget(label("XisCord","headline"),0,Qt::AlignHCenter);
    form->addSpacing(7);
    savedRow=new QWidget;
    auto saved=box(savedRow,true,{},7);
    choices=new QComboBox;choices->setObjectName("savedBots");choices->setAccessibleName("Choose a saved bot or a new token");
    choices->setMinimumWidth(0);choices->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    forget=new QPushButton("Forget…");forget->setObjectName("forgetBot");
    saved->addWidget(choices,1);saved->addWidget(forget);form->addWidget(savedRow);
    token=passwordField("token");
    field=label("Discord bot token","name");
    field->setBuddy(token);form->addWidget(field);form->addWidget(token);
    remember=new QCheckBox("Remember this bot on this device");
    remember->setObjectName("rememberBot");
    remember->setToolTip("Save an encrypted token with a passphrase or desktop keyring.");
    form->addWidget(remember);
    hint=label({},"hint",true);form->addWidget(hint);
    // Keep the V2 login form compact. The optional intent and the log
    // viewer are available through the gear before a bot connects.
    content=new QCheckBox("Request Message Content intent");
    content->setObjectName("messageContent");
    content->setToolTip("Enable this intent in the Developer Portal first. DMs and voice work without it.");
    auto extra=new QMenu(login);
    auto intent=new QWidgetAction(extra);
    auto controls=panel("loginTools");
    auto prefs=box(controls,false,{8,4,8,4},3);
    prefs->addWidget(content);
    intent->setDefaultWidget(controls);
    extra->addAction(intent);
    auto events=new QPushButton("Diagnostics…");
    events->setObjectName("openDiagnostics");prefs->addWidget(events);
    connect(events,&QPushButton::clicked,this,[this,extra]{extra->hide();diagnostics::show(this);});
    note=label({},"alert",true);
    note->setMinimumHeight(40);form->addWidget(note);
    auto buttons=box(nullptr,true,{},8);
    preview=new QPushButton("Offline preview");
    preview->setObjectName("preview");
    connect(preview,&QPushButton::clicked,this,&Window::offline);
    auto options=tool("settings","Bot options and diagnostics",17);
    options->setObjectName("botOptions");
    options->setMenu(extra);options->setPopupMode(QToolButton::InstantPopup);
    submit=new QPushButton("Log In");
    submit->setObjectName("submit");submit->setMinimumWidth(96);
    buttons->addWidget(preview);buttons->addStretch(1);buttons->addWidget(options);buttons->addWidget(submit);
    form->addLayout(buttons);
    connect(token,&QLineEdit::textChanged,this,&Window::updateButtons);
    connect(token,&QLineEdit::returnPressed,this,&Window::authenticate);
    connect(submit,&QPushButton::clicked,this,&Window::authenticate);
    connect(choices,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{selectLogin();});
    connect(forget,&QPushButton::clicked,this,&Window::confirmForget);
    showLogin();
}
void Window::setBusy(bool state,QString message){
    busy=state;
    for(auto item:{static_cast<QWidget*>(token),savedRow,static_cast<QWidget*>(content),static_cast<QWidget*>(remember)})
        item->setEnabled(!busy);
    preview->setEnabled(!busy && !session);
    note->setText(message);
    updateButtons();
}
void Window::showLogin(QString msg,QString selected){
    setWindowTitle("XisCord V"+QCoreApplication::applicationVersion()+" — Sign in");
    login->show();
    {
        QSignalBlocker block(choices);
        choices->clear();choices->addItem("Enter a new bot token",QString());
        try{
            for(const auto &item:store.entries()){
                const auto type=item.mode==Mode::Passphrase?"Passphrase":item.mode==Mode::Keyring?"Keyring":"Unreadable";
                choices->addItem("Bot "+item.id+"  ·  "+type,item.id);
                choices->setItemData(choices->count()-1,int(item.mode),Qt::UserRole+1);
                choices->setItemData(choices->count()-1,"Bot "+item.id+"  ·  "+type,Qt::ToolTipRole);
            }
        }catch(const botstore::Error &){if(msg.isEmpty())msg="Saved bots unavailable. You can still sign in manually.";}
        savedRow->setVisible(choices->count()>1);
        choices->setCurrentIndex(selected.isEmpty()?(choices->count()>1?1:0):qMax(0,choices->findData(selected)));
    }
    selectLogin();
    if(!msg.isEmpty())note->setText(msg);
}
void Window::updateButtons(){
    const bool saved=choices->currentIndex()>0;
    const auto mode=Mode(choices->currentData(Qt::UserRole+1).toInt());
    bool canSubmit=saved?(mode==Mode::Keyring || (mode==Mode::Passphrase && !token->text().isEmpty())):
                         !token->text().trimmed().isEmpty();
    submit->setText(busy?"Working…":saved?"Unlock and log in":"Log In");
    submit->setEnabled(!busy && !session && canSubmit);
}
void Window::selectLogin(){
    const bool saved=choices->currentIndex()>0;
    const auto mode=Mode(choices->currentData(Qt::UserRole+1).toInt());
    const bool needField=!saved || mode==Mode::Passphrase;
    token->setText({});token->setVisible(needField);field->setVisible(needField);
    field->setText(saved?"Local passphrase":"Discord bot token");token->setAccessibleName(field->text());
    token->setPlaceholderText(saved?"Enter your passphrase":"Paste your bot token");
    remember->setChecked(false);remember->setVisible(!saved);
    forget->setVisible(saved);
    if(!saved)hint->setText("Bot accounts only. Saved tokens are encrypted with your passphrase or desktop keyring.");
    else if(mode==Mode::Keyring)hint->setText("Your desktop keyring will unlock this bot. Discord will verify its identity again.");
    else if(mode==Mode::Passphrase)hint->setText("Unlock this saved bot on your device. Only the bot token goes to Discord.");
    else hint->setText("This entry is unreadable. Forget it or choose a new bot token.");
    choices->setToolTip(choices->currentText());
    setBusy(false);
    login->layout()->invalidate();
    const auto available=screen()->availableGeometry();
    const int limit=qMax(300,available.height()-52);
    auto form=login->layout();
    // Accommodate multi-line login errors on a short desktop.
    auto measure=[&]{
        form->invalidate();
        return qMax(form->heightForWidth(402),form->sizeHint().height());
    };
    form->setContentsMargins(34,23,34,22);form->setSpacing(8);
    logo->setPixmap(windowIcon().pixmap(96,96));logo->show();
    int height=qMax(430,measure());
    if(height>limit) {
        form->setContentsMargins(24,10,24,10);form->setSpacing(5);
        logo->setPixmap(windowIcon().pixmap(52,52));height=measure();
        if(height>limit) {logo->hide();height=measure();}
    }
    setFixedSize(402,height);
    move(screen()->availableGeometry().center()-rect().center());
    if(needField)token->setFocus();else submit->setFocus();
}
void Window::offline(){
    if(session || busy)return;
    token->clear();remember->setChecked(false);
    auto local=new Session(this);
    local->demo=std::make_unique<Demo>();
    if(!validId(id(local->demo->me))){
        local->deleteLater();showLogin("Could not load the bundled preview.");return;
    }
    local->me=local->demo->me;
    local->me["bot"]=true;
    local->demo->me=local->me;
    local->demo->simulate({});
    session=local;
    openChat();
}
void Window::authenticate() {
    if(session || busy || !submit->isEnabled())return;
    auto value=token->text().toUtf8();token->setText({});
    if(choices->currentIndex()==0){verify(std::move(value));return;}
    auto job=std::make_shared<Operation>();
    job->id=choices->currentData().toString();job->mode=Mode(choices->currentData(Qt::UserRole+1).toInt());
    job->action=botstore::Action::Load;job->pass=std::move(value);
    setBusy(true,"Unlocking locally…");
    perform(this,store,job,[this,job]{
        if(!job->error.isEmpty()){showLogin(job->error,job->id);return;}
        verify(std::move(job->raw),job->id);
    });
}
void Window::verify(QByteArray value,QString expected){
    setBusy(true,"Verifying bot identity with Discord…");
    session=new Session(this,testTransport?testTransport():nullptr);
    session->messageContent=content->isChecked();
    auto owner=session;
    session->login(value,[this,owner,expected](Response r){
        if(session!=owner)return;
        if(!r.ok() || session->verifiedBot().isEmpty() || (!expected.isEmpty() && expected!=id(session->me))){
            session->deleteLater();session=nullptr;
            showLogin(r.ok()?"Saved bot identity mismatch. Sign in with a new bot token.":r.error,expected.isEmpty()?"new":expected);
            return;
        }
        busy=false;
        auto prompt=expected.isEmpty() && remember->isChecked();
        session->onBotReady=[this,owner,prompt]{
            if(session!=owner || !chat || session->authPaused())return;
            saveAction->setEnabled(true);
            if(prompt)offerSave();
        };
        openChat();
    });
    botstore::wipe(value);
}
void Window::confirmForget(){
    if(busy || session || choices->currentIndex()<=0)return;
    auto uid=choices->currentData().toString();
    auto dialog=new QMessageBox(QMessageBox::Question,"Forget saved bot?",
        "Delete the encrypted token for bot "+uid+" on this device? This leaves the bot installed on Discord.",
        QMessageBox::Yes|QMessageBox::Cancel,this);
    dialog->setObjectName("confirmForget");
    dialog->setWindowModality(Qt::WindowModal);dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->button(QMessageBox::Yes)->setText("Forget bot");dialog->setDefaultButton(QMessageBox::Cancel);
    connect(dialog,&QMessageBox::finished,this,[this,uid](int choice){
        if(choice!=QMessageBox::Yes || session || busy)return;
        auto job=std::make_shared<Operation>();job->id=uid;job->action=botstore::Action::Forget;
        setBusy(true,"Removing encrypted token…");
        perform(this,store,job,[this,job]{
            showLogin(!job->error.isEmpty()?job->error:job->message.isEmpty()?"Saved bot removed.":job->message);
        });
    });
    dialog->open();
}
Window::~Window() {
    if(chat && chat->voice) chat->voice->shutDown();
}
void Window::openChat() {
    if(auto panel=findChild<QDialog*>("liveDiagnostics"))panel->close();
    login->hide();
    const auto bounds=screen()->availableGeometry();
    setMaximumSize(QWIDGETSIZE_MAX,QWIDGETSIZE_MAX);
    setMinimumSize(chatMinimumSize(screen(),false));
    chat=new Chat(this,session,[this]{confirmLogout();});
    // A scaled desktop can be narrower than the regular sidebar and chat tools.
    // Use the existing folding layout for this window without saving a preference.
    if(bounds.width()-20<747)chat->setCompact(true,false);
    auto menu=chat->settings->menu();
    saveAction=new QAction("Save encrypted bot token…",chat);saveAction->setObjectName("saveBot");
    saveAction->setVisible(!session->demo);saveAction->setEnabled(false);menu->insertAction(menu->actions().last(),saveAction);
    connect(saveAction,&QAction::triggered,this,&Window::offerSave);
    layoutBox->addWidget(chat);
    setWindowTitle("XisCord V"+QCoreApplication::applicationVersion()+
                   (session->demo?" — Offline preview":" — "+display(session->me)+" · Bot"));
    resize(qMin(chat->compactMode?820:1140,bounds.width()-20),qMin(chat->compactMode?540:750,bounds.height()-60));
    move(bounds.center()-rect().center());
    chat->show();
}
void Window::confirmLogout() {
    if(busy || !chat || chat->findChild<QMessageBox*>("confirmLogout")) return;
    if(!chat->jobs.isEmpty()) {chat->status("Finish or cancel pending sends before logging out.");return;}
    if(session->demo){logout();return;}
    QString message="The bot will leave voice. Unsent attachments and drafts will be lost.";
    try{
        for(const auto &entry:store.entries())if(entry.id==id(session->me)){
            message+="\n\nYour encrypted token stays on this device. Choose Forget on the sign-in screen to remove it.";
        }
    }catch(const botstore::Error &){}
    auto dialog=new QMessageBox(QMessageBox::Question,"Sign out your bot?",message,QMessageBox::Yes|QMessageBox::Cancel,chat);
    dialog->setObjectName("confirmLogout");
    dialog->button(QMessageBox::Yes)->setText("Sign out");
    dialog->setDefaultButton(QMessageBox::Cancel);
    dialog->setEscapeButton(QMessageBox::Cancel);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog,&QMessageBox::finished,chat,[this](int result){if(result==QMessageBox::Yes) logout();});
    dialog->open();
}
void Window::logout() {
    if(busy || !chat) return;
    if(!chat->jobs.isEmpty()) {chat->status("Finish or cancel pending sends before logging out.");return;}
    if(chat->voice) chat->voice->shutDown();
    chat->poll.stop();chat->revisions.stop();chat->background.stop();chat->media->stop();
    chat->hide();layoutBox->removeWidget(chat);chat->deleteLater();
    const auto uid=session->demo?QString():id(session->me);
    chat=nullptr;session=nullptr;saveAction=nullptr;
    showLogin({},uid);
    content->setChecked(false);
}
void Window::changeEvent(QEvent *e) {
    QWidget::changeEvent(e);
    if(!chat) return;
    if(e->type()==QEvent::WindowStateChange && isMinimized()) {
        if(chat->voice) chat->voice->minimise();
        chat->revisions.stop();
        chat->media->stop();
        QTimer::singleShot(0,&chat->desk,&Desktop::minimiseWindow);
    } else if(e->type()==QEvent::ActivationChange) chat->markRead();
    else if(e->type()==QEvent::WindowStateChange) {
        chat->resumeVisibleChecks();chat->queueViewport();chat->media->schedule();
    }
}
void Window::closeEvent(QCloseEvent *e) {
    if(busy && (!session || chat)){e->ignore();return;}
    if(chat && chat->voice)chat->voice->shutDown();
    token->setText({});QWidget::closeEvent(e);
}
void Window::offerSave(){
    if(busy || !session || !chat || !saveAction || !saveAction->isEnabled() ||
       session->authPaused() || session->verifiedBot().isEmpty() || chat->findChild<QDialog*>("saveDialog"))return;
    const auto uid=id(session->me);
    bool replacing=false;
    try{for(const auto &entry:store.entries())if(entry.id==uid)replacing=true;}
    catch(const botstore::Error &e){QMessageBox::warning(chat,"Bot storage",e.message);return;}
    auto dialog=new SaveDialog(chat);
    dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->setObjectName("saveDialog");
    dialog->setWindowTitle("XisCord Bot  ·  Encrypted storage");
    dialog->setFixedWidth(404);
    auto form=box(dialog,false,{24,20,24,20},10);
    form->addWidget(label(replacing?"Replace saved token":"Save encrypted token","header"));
    form->addWidget(label("Bot "+uid+"  ·  @"+session->me.value("username").toString().left(32),"name",true));
    if(replacing)form->addWidget(label("Saving replaces the existing token and unlock method for this bot on this device.","hint",true));
    auto method=new QComboBox;method->setObjectName("protection");method->setAccessibleName("Unlock method");
    method->addItem("Local passphrase");method->addItem("Desktop keyring");
    form->addWidget(method);
    auto info=label({},"hint",true);form->addWidget(info);
    auto first=passwordField("passphrase"),second=passwordField("confirmPassphrase");
    first->setPlaceholderText("New passphrase");second->setPlaceholderText("Confirm passphrase");
    first->setAccessibleName("New passphrase");second->setAccessibleName("Confirm passphrase");
    first->setMaxLength(512);second->setMaxLength(512);
    form->addWidget(first);form->addWidget(second);
    auto status=label({},"alert",true);status->setObjectName("saveStatus");status->setMinimumHeight(37);
    form->addWidget(status);
    auto actions=box(nullptr,true,{},6);form->addLayout(actions);
    auto cancel=new QPushButton("Cancel"),save=new QPushButton(replacing?"Replace token":"Save token");
    save->setObjectName("submit");save->setDefault(true);cancel->setAutoDefault(false);
    actions->addWidget(cancel);actions->addStretch(1);actions->addWidget(save);
    auto refresh=[=]{
        const bool local=method->currentIndex()==0;
        first->setVisible(local);second->setVisible(local);
        first->setText({});second->setText({});status->clear();
        info->setText(local?"Choose a unique passphrase of at least 12 characters. You’ll need it each time you unlock this bot.":
            "Your desktop keyring stores the encryption key. Anyone with access to your unlocked keyring can sign in as this bot.");
        if(local)first->setFocus();
        dialog->adjustSize();
    };
    connect(method,QOverload<int>::of(&QComboBox::currentIndexChanged),dialog,refresh);
    connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
    connect(save,&QPushButton::clicked,dialog,[=]{
        if(!session || busy || dialog->pending || uid!=id(session->me) || session->authPaused() || !chat->live){
            status->setText("Reconnect the bot before saving.");return;
        }
        const bool local=method->currentIndex()==0;
        if(local && first->text().trimmed().size()<12){status->setText("Choose a passphrase of at least 12 characters.");return;}
        if(local && first->text()!=second->text()){status->setText("The passphrases don’t match.");second->setText({});second->setFocus();return;}
        if(local && session->containsSecret(first->text())){status->setText("Use a passphrase separate from your bot token.");return;}
        auto job=std::make_shared<Operation>();
        job->id=uid;job->raw=session->verifiedBot();job->action=botstore::Action::Store;
        job->mode=local?Mode::Passphrase:Mode::Keyring;
        if(local)job->pass=first->text().toUtf8();
        first->setText({});second->setText({});
        method->setEnabled(false);first->setEnabled(false);second->setEnabled(false);
        save->setEnabled(false);cancel->setEnabled(false);busy=dialog->pending=true;
        status->setText(local?"Encrypting on this device…":"Waiting for your desktop keyring…");
        perform(this,store,job,[=,guard=QPointer<SaveDialog>(dialog)]{
            busy=false;
            if(!guard)return;
            dialog->pending=false;
            if(!job->error.isEmpty()){
                method->setEnabled(true);first->setEnabled(true);second->setEnabled(true);
                save->setEnabled(true);cancel->setEnabled(true);
                status->setText(job->error);dialog->adjustSize();return;
            }
            dialog->accept();
            if(chat){
                if(!job->message.isEmpty())QMessageBox::warning(chat,"Token saved",job->message);
                else chat->status("Encrypted bot token saved. Select it on the sign-in screen.");
            }
        });
    });
    dialog->open();refresh();
}
