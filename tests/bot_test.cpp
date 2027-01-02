// SPDX-License-Identifier: GPL-3.0-only
// Exercise the bot client code with local HTTP replies and a socket pair.
// This test binary is never shipped in the application directory.
#include "window.hpp"
#include "profile.hpp"
#include "version.hpp"
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
#include <QtCore/qcryptographichash.h>
#ifndef XC_SOUP
#error "Bot fixtures need libsoup"
#endif
static int checks=0;
#define CHECK(expr) do {++checks; if(!(expr)){std::fprintf(stderr,"FAIL %s:%d  %s\n",__FILE__,__LINE__,#expr);std::abort();}} while(false)
static void wait(int ms=50) {
    QEventLoop loop;
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    loop.exec();
}
#include "fixture_network.hpp"
static void capture(QWidget &view,const char *name){
    const auto path=qEnvironmentVariable("XC_SHOTS");
    if(!path.isEmpty())CHECK(view.grab().save(path+"/"+name+".png"));
}
static void checkIcon(const QAbstractButton *button){
    CHECK(button && button->text().isEmpty() && !button->accessibleName().isEmpty());
    CHECK(!button->toolTip().isEmpty() && !button->icon().isNull());
    // An unknown symbol still creates a valid but completely transparent pixmap.
    const auto image=button->icon().pixmap(button->iconSize()).toImage();
    int visible=0;
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
        if(qAlpha(image.pixel(x,y))>96)++visible;
    CHECK(visible>8);
}
struct StoreCheck {
    static void until(std::function<bool()> ok){
        for(int i=0;i<700&&!ok();++i)wait(10);
        CHECK(ok());
    }
    static void keyring(){
        QHash<QByteArray,QByteArray> keys;
        bool locked=true;
        botstore::Store store({},[&](botstore::Action action,const QByteArray &slot,const QByteArray &key){
            if(locked)throw botstore::Error{"Desktop keyring locked."};
            if(action==botstore::Action::Store)keys[slot]=key;
            if(action==botstore::Action::Forget)keys.remove(slot);
            return keys.value(slot);
        });
        {
            FixtureGateway ws;
            Window w;w.store=store;w.testTransport=[](){return new FixtureNetwork;};
            w.show();wait();w.token->setText("synthetic.test.credential");w.submit->click();
            until([&]{return ws.opens==1;});
            ws.ready({{"user",w.session->me},{"session_id","private-session"}});
            until([&]{return w.saveAction->isEnabled();});
            CHECK(!w.findChild<QDialog*>("saveDialog"));
            w.saveAction->trigger();wait();
            auto dlg=w.findChild<QDialog*>("saveDialog");CHECK(dlg);
            dlg->findChild<QComboBox*>("protection")->setCurrentIndex(1);
            auto save=dlg->findChild<QPushButton*>("submit");
            CHECK(!dlg->findChild<QLineEdit*>("passphrase")->isVisible());
            save->click();until([&]{return !w.busy;});
            CHECK(w.chat->live && store.entries().isEmpty() && keys.isEmpty() && save->isEnabled());
            locked=false;save->click();until([&]{return !w.busy;});wait();
            CHECK(keys.size()==1 && keys.constBegin().value().size()==32 && store.entries().size()==1);
            w.logout();wait();
        }
        {
            FixtureGateway ws;
            Window w;w.store=store;w.testTransport=[](){return new FixtureNetwork;};
            w.show();wait();capture(w,"keyring");
            CHECK(!w.token->isVisible() && w.submit->isEnabled() && !w.session && ws.opens==0);
            locked=true;w.submit->click();until([&]{return !w.busy;});
            CHECK(!w.session && ws.opens==0 && w.note->text().contains("locked"));
            locked=false;w.submit->click();until([&]{return ws.opens==1;});
            ws.ready({{"user",w.session->me},{"session_id","private-session"}});
            until([&]{return w.chat->live;});
            w.logout();wait();
            w.forget->click();wait();
            auto dlg=w.findChild<QMessageBox*>("confirmForget");CHECK(dlg);
            dlg->button(QMessageBox::Yes)->click();
            until([&]{return !w.busy && w.choices->count()==1;});
            CHECK(keys.isEmpty() && store.entries().isEmpty());
        }
        std::puts("PASS  Keyring UI unavailable, retry, save, unlock and forget");
    }
    static void run(){
        const QString pass="synthetic local passphrase 360";
        const auto raw="synthetic.test.credential";
        const auto path=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/xiscord-bot/1.xcb";
        CHECK(!QFileInfo::exists(path));
        {
            Window w;w.show();wait();
            w.testTransport=[](){auto f=new FixtureNetwork;f->demo.me["bot"]=false;return f;};
            w.remember->setChecked(true);w.token->setText(raw);w.submit->click();
            until([&]{return !w.busy;});
            CHECK(!w.chat && !w.session && !QFileInfo::exists(path) && !w.findChild<QDialog*>("saveDialog"));
        }
        {
            FixtureGateway ws;
            Window w;w.show();wait();
            w.testTransport=[](){return new FixtureNetwork;};
            w.remember->setChecked(true);w.token->setText(raw);w.submit->click();
            until([&]{return ws.opens==1;});
            CHECK(w.chat && !w.saveAction->isEnabled() && !QFileInfo::exists(path));
            ws.ready({{"user",Obj{{"id","1"},{"bot",false}}},{"session_id","private-session"}});
            until([&]{return w.session->authPaused();});
            CHECK(!w.findChild<QDialog*>("saveDialog") && !w.saveAction->isEnabled() && !QFileInfo::exists(path));
            w.logout();wait();
        }
        {
            FixtureGateway ws;
            Window w;w.show();wait();
            w.testTransport=[](){return new FixtureNetwork;};
            w.remember->setChecked(true);w.token->setText(raw);w.submit->click();
            until([&]{return ws.opens==1;});
            CHECK(!QFileInfo::exists(path));
            ws.ready({{"user",w.session->me},{"session_id","private-session"}});
            until([&]{return w.findChild<QDialog*>("saveDialog");});
            auto dlg=w.findChild<QDialog*>("saveDialog");
            CHECK(w.saveAction->isEnabled() && !QFileInfo::exists(path));wait();
            auto first=dlg->findChild<QLineEdit*>("passphrase");
            auto confirm=dlg->findChild<QLineEdit*>("confirmPassphrase");
            auto save=dlg->findChild<QPushButton*>("submit");
            CHECK(first && confirm && save && first->echoMode()==QLineEdit::Password && confirm->echoMode()==QLineEdit::Password);
            capture(*dlg,"savebot");
            first->setText("short");confirm->setText("short");save->click();
            CHECK(!w.busy && !QFileInfo::exists(path));
            first->setText(pass);confirm->setText("different");save->click();CHECK(!w.busy && confirm->text().isEmpty());
            confirm->setText(pass);save->click();CHECK(w.busy && first->text().isEmpty() && confirm->text().isEmpty());
            until([&]{return !w.busy;});wait();
            QFile f(path);CHECK(f.open(QIODevice::ReadOnly));auto data=f.readAll();
            CHECK(!data.contains(raw) && !data.contains(pass.toUtf8()) && !data.contains("pixel"));
            CHECK(!w.findChild<QDialog*>("saveDialog"));
            w.logout();wait();
            CHECK(!w.session && !w.chat && w.choices->count()==2 && w.choices->currentData()=="1");
            CHECK(w.token->text().isEmpty() && !w.remember->isVisible() && !w.submit->isEnabled());
        }
        {
            FixtureGateway ws;
            Window w;int attempts=0;
            w.testTransport=[&]{++attempts;auto f=new FixtureNetwork;if(attempts==1)f->demo.me["id"]="2";return f;};
            w.show();wait();capture(w,"unlock");
            CHECK(!w.session && attempts==0 && ws.opens==0 && w.choices->currentData()=="1");
            w.token->setText("wrong passphrase");w.submit->click();
            until([&]{return !w.busy;});
            CHECK(!w.session && !w.chat && attempts==0 && !w.token->text().size() && QFileInfo::exists(path));
            w.token->setText(pass);w.submit->click();
            until([&]{return !w.busy;});
            CHECK(!w.session && !w.chat && attempts==1 && ws.opens==0 && w.note->text().contains("mismatch"));
            w.token->setText(pass);w.submit->click();
            until([&]{return ws.opens==1;});CHECK(attempts==2);
            ws.ready({{"user",w.session->me},{"session_id","private-session"}});
            until([&]{return w.chat->live && w.saveAction->isEnabled();});
            CHECK(!w.findChild<QDialog*>("saveDialog") && w.chat->voice);
            w.saveAction->trigger();wait();auto dialog=w.findChild<QDialog*>("saveDialog");
            CHECK(dialog && dialog->findChild<QPushButton*>("submit")->text()=="Replace token");
            dialog->reject();wait();w.logout();wait();
            w.forget->click();wait();auto box=w.findChild<QMessageBox*>("confirmForget");
            CHECK(box);box->button(QMessageBox::Cancel)->click();wait();
            CHECK(QFileInfo::exists(path));
            w.forget->click();wait();box=w.findChild<QMessageBox*>("confirmForget");
            CHECK(box);box->button(QMessageBox::Yes)->click();
            until([&]{return !w.busy && w.choices->count()==1;});
            CHECK(!QFileInfo::exists(path) && !w.savedRow->isVisible() && w.remember->isVisible() && !w.remember->isChecked());
        }
        {
            Window w;w.show();wait();
            CHECK(w.choices->count()==1 && w.token->text().isEmpty() && !w.session);
        }
        std::puts("PASS  Verified-only saving, restart, wrong passphrase, identity match, unlock and forget");
    }
};
struct VoiceCheck {
    using P=VoiceController::Phase;
    static void emoji(){
        MessageText line("Hi ❤️ there");
        CHECK(line.textFormat()==Qt::PlainText && line.text()=="Hi :heart: there");
        line.resetSimple("🔥");CHECK(line.text()==":fire:");
        line.resetSimple("no emoji");CHECK(line.text()=="no emoji");
        MessageText named("left <:heart:123> **<a:happy_dance:456>** right 😂");
        CHECK(named.text()=="left :heart: <b>:happy_dance:</b> right :joy:");
        MessageText quote("see <:a_b_c:987> :a_b_c: ❤️",true);
        CHECK(quote.text()=="see :a_b_c: :a_b_c: :heart:");
        MessageText hidden("before ||<a:private_emoji:123> ❤️|| after");
        CHECK(!hidden.text().contains("private_emoji") && !hidden.text().contains(":heart:"));
        CHECK(hidden.text().contains("before") && hidden.text().contains("after"));
        hidden.linkActivated("spoiler:1");
        CHECK(hidden.text()=="before :private_emoji: :heart: after");
        MessageText literal("left `<:example:9>` <img src=x> ❤️ right");
        CHECK(!literal.text().contains("<img") && literal.text().contains("&lt;:example:9&gt;"));
        CHECK(literal.text().endsWith(":heart: right"));
        CHECK(emojiLabels(searchableText("hi <:wave:89> ❤️ ||<:secret:12>||"))=="hi :wave: :heart: [SPOILER]");
        std::puts("PASS  Emoji labels in text, markup, quotes, spoilers, search and recycled rows");
    }
    static void avatars(VoiceController *v,FixtureNetwork *http){
        const QString bot="/avatars/1/bot_photo.png",profile="/avatars/31/iris.png",
            guild="/guilds/10/users/31/avatars/a_override.png",slow="/avatars/31/slow.png";
        auto painted=[](QListWidget *list,int role,const QString &uid,const QColor &color){
            for(int i=0;i<list->count();++i){
                auto row=list->item(i);
                if(row->data(role).toString()!=uid || row->icon().isNull())continue;
                auto img=row->icon().pixmap(20,20).toImage();
                return img.pixelColor(img.width()/2,img.height()/2).rgb()==color.rgb();
            }
            return false;
        };
        auto sidebar=[&](QString uid,QString path){
            return painted(v->roomList,Qt::UserRole+2,uid,http->photos.value(path));
        };
        FixtureGateway::until([&]{return sidebar("1",bot) && sidebar("31",profile);});
        CHECK(!http->avatarPaths.contains("/avatars/32/unused.png"));
        v->showPeople();
        CHECK(painted(v->people,Qt::UserRole,"31",http->photos.value(profile)));
        auto state=[&](Obj member){
            v->dispatch("VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id","99"},
                {"user_id","31"},{"member",member}});
        };
        state({{"user",Obj{{"id","31"},{"avatar","slow"}}}});
        FixtureGateway::until([&]{return http->avatarPaths.contains(slow);});
        state({{"avatar","a_override"},{"user",Obj{{"id","31"},{"avatar","iris"}}}});
        state({}); // Mute-only update, with no profile data.
        FixtureGateway::until([&]{return sidebar("31",guild);});
        wait(160);
        CHECK(sidebar("31",guild) && painted(v->people,Qt::UserRole,"31",http->photos.value(guild)));
        state({{"avatar",QJsonValue::Null}});
        FixtureGateway::until([&]{return sidebar("31",profile);});
        CHECK(http->avatarPaths.count(profile)==1 && http->avatarPaths.count(bot)==1);
        CHECK(Media::userPhoto({{"id","4194304"},{"avatar",QJsonValue::Null}}).endsWith("/embed/avatars/1.png"));
        CHECK(Media::userPhoto({{"id","31"},{"avatar","bad/hash"}}).isEmpty());
        CHECK(Media::guildPhoto("10","31","a_bad?x").isEmpty());
        v->chat->setLowMemory(true);wait();
        CHECK(!sidebar("31",profile) && !painted(v->people,Qt::UserRole,"31",http->photos.value(profile)));
        v->chat->setLowMemory(false);
        FixtureGateway::until([&]{return sidebar("31",profile);});
        // Activity-only updates leave the roster, icon and selection intact.
        v->refreshRooms();
        const auto selected=v->people->currentItem();
        const auto peer=v->people->item(v->peopleRows.value("31",-1));
        const auto sidebarRow=v->roomList->item(v->sidebarPeers.value("31",-1));
        CHECK(peer && sidebarRow && selected);
        const auto iconKey=sidebarRow->icon().cacheKey();
        v->receiveWorker("speaking 31");
        CHECK(peer->text().contains("Speaking") && sidebarRow->data(Qt::UserRole+5).toBool());
        CHECK(!v->redrawRooms.isActive() && v->people->currentItem()==selected);
        v->receiveWorker("speaking 31");
        v->receiveWorker("speaking 1");
        CHECK(!peer->text().contains("Speaking") && !sidebarRow->data(Qt::UserRole+5).toBool());
        CHECK(!v->redrawRooms.isActive() && sidebarRow->icon().cacheKey()==iconKey);
        v->receiveWorker("speaking 87");
        CHECK(v->members.contains("87") && v->redrawRooms.isActive());
        v->receiveWorker("left 87");
        CHECK(!v->peopleRows.contains("87") && !v->speaking.contains("87"));
        v->receiveWorker("speaking");
        v->peoplePanel->close();wait();
        CHECK(v->peopleRows.isEmpty());
        std::puts("PASS  Speaker updates preserve roster, participant selection and avatars");
        std::puts("PASS  Voice avatars, server overrides, partial events, late images and shared cache");
    }
    static void testLogin(){
        Window login;
        login.show();wait();
        CHECK(login.windowTitle().contains("XisCord V3."));
        CHECK(login.token->echoMode()==QLineEdit::Password);
        CHECK(!login.findChild<QComboBox*>("accounts"));
        CHECK(login.findChildren<QLineEdit*>().size()==1 && login.findChildren<QCheckBox*>().size()==2);
        CHECK(!login.findChild<QCheckBox*>("messageContent")->isChecked());
        CHECK(!login.findChild<QCheckBox*>("rememberBot")->isChecked());
        CHECK(!login.findChild<QComboBox*>("savedBots")->isVisible());
        auto submit=login.findChild<QPushButton*>("submit");
        CHECK(submit->text()=="Log In" && !submit->isEnabled());
        CHECK(login.findChild<QLabel*>("headline")->text()=="XisCord");
        capture(login,"signin");
        auto options=login.findChild<QToolButton*>("botOptions");CHECK(options && options->menu());
        options->menu()->popup(login.mapToGlobal(QPoint(50,40)));wait();
        CHECK(login.findChild<QCheckBox*>("messageContent")->isVisible());
        login.findChild<QPushButton*>("openDiagnostics")->click();wait();
        auto panel=login.findChild<QDialog*>("liveDiagnostics");
        CHECK(panel && panel->isVisible());
        panel->close();wait();
        for(auto input:{"Bearer synthetic","Bot Bot token","two tokens","Bot abc\nxyz"}){
            login.token->setText(input);submit->click();
            CHECK(!login.session && !login.chat && login.token->text().isEmpty());
        }
    }
    static void chatPerformance(Chat *chat){
        auto row=[&](int n,QString text=QString()){
            return Obj{{"id",QString::number(n)},{"channel_id",chat->channel},
                       {"author",chat->me},{"timestamp","2026-12-30T12:00:00Z"},
                       {"content",text.isEmpty()?QString("line %1").arg(n):text}};
        };
        chat->findText->clear();
        chat->following=true;
        Rows messages;
        for(int n=1000;n<1150;++n)messages.append(row(n));
        chat->render(messages);wait(100);
        CHECK(chat->firstPaint>2 && chat->rendered.contains("1149"));
        auto retained=chat->rendered.value("1149");
        chat->reveals["1000"].insert(1);chat->shownFiles["1001"].insert("file");
        chat->addMessages({row(1150),row(1151,"❤️ ||hidden_token|| <:party:128>")});
        wait(80);
        CHECK(chat->rows.size()==150 && id(chat->rows.constFirst())=="1002");
        CHECK(!chat->reveals.contains("1000") && !chat->shownFiles.contains("1001"));
        CHECK(chat->rendered.value("1149")==retained && chat->rendered.contains("1151"));
        CHECK(chat->bar()->value()==chat->bar()->maximum());
        // Simulate a POST completing before the earlier message is polled.
        chat->addMessages({row(1153)});
        chat->addMessages({row(1152),row(1153)});
        wait(80);
        CHECK(chat->rows.size()==150 && id(chat->rows.at(148))=="1152" && id(chat->rows.at(149))=="1153");

        chat->findPanel->show();wait();
        chat->findText->setText(":PARTY:");
        CHECK(chat->matches==QStringList{"1151"} && chat->searchLines.size()==150);
        const auto prepared=chat->searchLines.constData();
        chat->findText->setText("hidden_token");
        CHECK(chat->matches.isEmpty() && chat->searchLines.constData()==prepared);
        chat->findText->setText("❤️");
        CHECK(chat->matches==QStringList{"1151"});
        chat->applyRevisions({{"1151",Obj{{"content","new content"}}}},{});
        CHECK(chat->matches.isEmpty());
        chat->findText->setText("new content");CHECK(chat->matches==QStringList{"1151"});
        chat->applyRevisions({},{"1151"});
        CHECK(chat->matches.isEmpty());
        chat->findText->setText(display(chat->me));CHECK(chat->matches.size()==149);
        chat->setLowMemory(true);
        CHECK(chat->searchLines.isEmpty() && chat->matches.size()==50);
        chat->setLowMemory(false);chat->findText->clear();
        CHECK(chat->searchLines.isEmpty());
        chat->resetView();
        std::puts("PASS  Live tail trimming, overlapping sends and search updates without spoiler leaks");

        chat->following=true;chat->detached=false;
        auto sample=row(2020);
        Obj custom{{"id","4523"},{"name","blob"}},heart{{"name","❤️"}};
        sample["reactions"]=Array{Obj{{"emoji",custom},{"count",1},{"me",false}},
                                  Obj{{"emoji",heart},{"count",2}}};
        chat->render({sample});
        auto widget=static_cast<MessageRow*>(chat->rendered.value("2020"));
        CHECK(widget && widget->reactionBar);
        auto grid=widget->reactionBar->layout();
        CHECK(grid && grid->count()==2);
        QPointer<QToolButton> first=static_cast<QToolButton*>(grid->itemAt(0)->widget());
        QPointer<QWidget> second=grid->itemAt(1)->widget();
        // A count arriving before the icon must survive the async callback.
        chat->applyReaction("2020",custom,true,false);
        CHECK(first.data()==grid->itemAt(0)->widget() && second.data()==grid->itemAt(1)->widget());
        FixtureGateway::until([&]{return first && !first->icon().isNull();});
        CHECK(first->text()=="2");
        chat->applyReaction("2020",custom,true,true);
        chat->applyReaction("2020",custom,true,true);
        CHECK(first->isChecked() && first->text()=="3");
        chat->gatewayEvent("MESSAGE_REACTION_REMOVE_EMOJI",
                           {{"channel_id",chat->channel},{"message_id","2020"},{"emoji",custom}});
        CHECK(grid->count()==1 && grid->itemAt(0)->widget()->toolTip().contains("❤️"));
        chat->gatewayEvent("MESSAGE_REACTION_REMOVE_ALL",{{"channel_id",chat->channel},{"message_id","2020"}});
        CHECK(grid->count()==0 && widget->reactionBar->isHidden());
        std::puts("PASS  Reaction updates reuse buttons and preserve counts through late icon delivery");
    }
    static void preview(){
        FixtureGateway ws;
        Window login;
        login.show();wait();
        login.token->setText("should-be-cleared");
        login.findChild<QPushButton*>("preview")->click();wait(320);
        auto chat=login.chat;
        CHECK(chat && chat->session->demo && chat->session->verifiedBot().isEmpty() && login.token->text().isEmpty());
        auto v=chat->voice;
        CHECK(v && v->rooms.size()==3 && v->phase==P::Idle && !v->link && !v->worker);
        CHECK(chat->channel=="80007" && !chat->rows.isEmpty() && ws.opens==0);
        CHECK(!chat->session->nativeVoiceAvailable() && !chat->live && !chat->poll.isActive());
        CHECK(!v->roomList->isEnabled());
        if(login.screen()->availableGeometry().width()-20<747)CHECK(chat->compactMode);
        checkIcon(chat->findChild<QPushButton*>("exitPreview"));
        checkIcon(chat->attachmentsButton);
        checkIcon(chat->cancelUpload);
        checkIcon(chat->retrySend);
        capture(login,"preview");
        v->chooseRoom(v->roomList->item(0));
        CHECK(!v->requested && !v->worker && !v->enabled && ws.opens==0);
        chat->findChild<QToolButton*>("searchChat")->click();wait();
        CHECK(chat->findPanel->isVisible());
        chat->findText->setText("a");wait();
        auto findButton=[chat](const QString &name)->QToolButton*{
            for(auto b:chat->findPanel->findChildren<QToolButton*>())
                if(b->accessibleName()==name)return b;
            return nullptr;
        };
        auto previous=findButton("Previous result"),next=findButton("Next result"),close=findButton("Close search");
        checkIcon(previous);checkIcon(next);checkIcon(close);
        CHECK(chat->matches.size()>1);
        next->click();CHECK(chat->matchPosition==1);
        previous->click();CHECK(chat->matchPosition==0);
        checkIcon(chat->jump);
        capture(login,"search");
        chat->showJump(true);
        CHECK(chat->jump->text()=="New messages" && chat->jump->accessibleName().contains("New messages"));
        chat->jump->click();CHECK(chat->jump->isHidden() && chat->following);
        close->click();CHECK(chat->findPanel->isHidden());
        chat->findChild<QToolButton*>("searchChat")->click();
        chat->channels->setCurrentItem(chat->channelItems.value("80001"));wait();
        CHECK(!chat->findPanel->isVisible() && chat->emptyPanel->isVisible());
        const QString source="Test ❤️ message <:party_blob:123> end";
        chat->editor->setPlainText(source);
        chat->sendButton->click();wait(140);
        CHECK(!chat->rows.isEmpty() && !chat->emptyPanel->isVisible() && ws.opens==0);
        CHECK(chat->rows.last()["content"].toString()==source);
        auto row=chat->rendered.value(id(chat->rows.last()));
        CHECK(row && row->isVisible());
        auto label=row->findChild<QLabel*>("body");
        CHECK(label && label->isVisible() && label->height()>0 && label->text()=="Test :heart: message :party_blob: end");
        chat->findText->setText(":heart:");CHECK(chat->matches.size()==1);
        chat->findText->setText("❤️");CHECK(chat->matches.size()==1);
        auto cat=chat->channels->item(0);
        CHECK(cat && cat->data(Qt::UserRole+7).isValid());
        chat->collapseSection(cat);CHECK(chat->channels->item(2)->isHidden());
        chat->collapseSection(cat);CHECK(!chat->channels->item(2)->isHidden());
        chatPerformance(chat);
        if(chat->hiddenSide)chat->sidebarToggle->click();
        chat->buttons.value("dm")->click();
        CHECK(chat->channelItems.size()==5 && chat->voice->voiceHeader->isHidden());
        checkIcon(chat->openDirect);
        chat->recipientId->setText("2");chat->openDirect->click();
        FixtureGateway::until([&]{return chat->channel=="20" && chat->editor->isEnabled();});
        CHECK(chat->rows.size()==1 && chat->heading->text()=="Nora" && ws.opens==0);
        chat->editor->setPlainText("See you there!");
        chat->sendButton->click();
        FixtureGateway::until([&]{return chat->rows.size()==2 && !chat->sending;});
        CHECK(ws.opens==0 && chat->rows.last()["content"]=="See you there!");
        capture(login,"inbox");
        // Opening the conversation folds the sidebar again on narrow displays.
        if(chat->hiddenSide)chat->sidebarToggle->click();
        QTemporaryDir draft;
        CHECK(draft.isValid());
        QFile notes(draft.filePath("notes.txt"));
        CHECK(notes.open(QIODevice::WriteOnly) && notes.write("draft")==5);
        notes.close();
        chat->chooseFiles({notes.fileName()});
        chat->findChild<QToolButton*>("searchChat")->click();
        chat->findText->setText("café");wait();
        CHECK(chat->attachmentsButton->isVisible() && !chat->cancelUpload->isVisible());
        capture(login,"dm-tools");
        CHECK(chat->middle->isVisible() && chat->findPanel->x()>chat->middle->geometry().right());
        chat->setCompact(true,false);login.resize(640,480);wait();
        CHECK(chat->openDirect->isVisible() && chat->recipientId->width()>90);
        CHECK(close->isVisible() && chat->findText->width()>70);
        capture(login,"dm-compact");
        chat->cancel();CHECK(chat->attachmentsButton->isHidden() && chat->files.isEmpty());
        chat->findChild<QPushButton*>("exitPreview")->click();wait();
        CHECK(!login.session && !login.chat && login.token->isVisible() && ws.opens==0);
        std::puts("PASS  V2 login and isolated offline preview, navigation and local send");
    }
    static void denied(){
        for(int i=0;i<9;++i){
            auto http=new FixtureNetwork;
            Session session(nullptr,http);
            switch(i){
            case 0:http->demo.me.remove("bot");break;
            case 1:http->demo.me["bot"]=false;break;
            case 2:http->demo.me["bot"]="true";break;
            case 3:http->demo.me["bot"]=1;break;
            case 4:http->demo.me["id"]="0";break;
            case 5:http->force=401;break;
            case 6:http->gateway["url"]="wss://gateway.discord.gg.invalid";break;
            case 7:http->gateway["session_start_limit"]=Obj{{"remaining",0}};break;
            case 8:http->force=302;break;
            }
            bool finished=false;
            session.login("synthetic.test.credential",[&](Response r){
                CHECK(!r.ok() && !r.error.contains("synthetic"));finished=true;
            });
            FixtureGateway::until([&]{return finished;});
            CHECK(session.verifiedBot().isEmpty() && !session.nativeVoiceAvailable() && session.me.isEmpty());
            const int count=http->paths.size();
            CHECK(count==((i==6||i==7)?2:1) && http->paths.first()=="/users/@me");
            session.call("/users/@me/guilds?limit=200",[](Response r){CHECK(!r.ok());});
            CHECK(http->paths.size()==count);
        }
    }
    static void history(Chat *chat,FixtureNetwork *http){
        const auto cid=chat->channel;
        Obj original{{"id","101"},{"channel_id",cid},{"content","first"},{"author",chat->me}};
        Obj quote{{"id","102"},{"channel_id",cid},{"content","reply"},{"author",chat->me},
                  {"referenced_message",original}};
        chat->render({quote});
        chat->setReply(original);
        chat->gatewayEvent("MESSAGE_UPDATE",{{"id","101"},{"channel_id",cid},{"content","edited"}});
        CHECK(chat->rows.first().value("referenced_message").toObject().value("content")=="edited");
        CHECK(chat->rows.first().value("content")=="reply");
        chat->gatewayEvent("MESSAGE_DELETE",{{"id","101"},{"channel_id",cid}});
        CHECK(!chat->rows.first().contains("referenced_message") && chat->reply.isEmpty());
        chat->render({original,quote});
        chat->gatewayEvent("MESSAGE_DELETE_BULK",{{"channel_id",cid},{"ids",Array{"101","102"}}});
        CHECK(chat->rows.isEmpty() && chat->rendered.isEmpty());
        chat->pages.insert("88",CachedPage{{original},"101",false,0,0});chat->pageOrder<<"88";
        chat->gatewayEvent("MESSAGE_UPDATE",{{"id","101"},{"channel_id","88"},{"content","changed"}});
        CHECK(!chat->pages.contains("88") && !chat->pageOrder.contains("88"));

        const QString base="https://cdn.discordapp.com/attachments/10/42/one.png";
        auto file=[&](QString query){return Obj{{"id","42"},{"filename","one.png"},
            {"content_type","image/png"},{"url",base+query}};};
        original["attachments"]=Array{file("?ex=1")};
        chat->render({original});
        CHECK(sameAttachments(original.value("attachments"),Array{file("?ex=2")}));
        chat->applyRevisions({{"101",Obj{{"attachments",Array{file("?ex=2")}}}}},{});
        CHECK(chat->rows.first().value("attachments").toArray().first().toObject().value("url")==base+"?ex=2");
        bool fresh=false;
        for(auto tile:chat->media->tiles)if(tile && tile->originalSource==base+"?ex=2")fresh=true;
        CHECK(fresh);
        original.remove("attachments");

        // A revision denial invalidates a concurrent read, the editor, and
        // the cached page. Recovery requires a fresh successful history read.
        for(int count:{1,2}){
            chat->render(count==1?Rows{original}:Rows{original,quote});
            chat->revisions.start();
            FixtureGateway::until([&]{return chat->visibleIds().size()==count;});
            chat->cachePage();
            http->force=403;
            chat->revise();
            http->force=0;
            FixtureGateway::until([&]{return chat->activity.poll.denied;});
            CHECK(chat->rows.isEmpty() && !chat->editor->isEnabled() && !chat->pages.contains(cid));
            CHECK(!chat->revisions.isActive() && !chat->poll.isActive());
            chat->refresh();
            FixtureGateway::until([&]{return chat->editor->isEnabled() && !chat->rows.isEmpty();});
            CHECK(!chat->activity.poll.denied);
        }
        bool late=false;
        chat->readHistory(route(cid)+"?limit=50",[&](Response){late=true;});
        chat->denyHistory("Access changed.");wait();CHECK(!late && chat->rows.isEmpty());
        // A denial for the previous channel purges its cached page without
        // blanking whichever channel the user is now viewing.
        http->force=403;
        chat->readHistory(route(cid)+"?limit=50",[&](Response){late=true;});
        http->force=0;
        chat->leaveChannel();
        chat->pages.insert(cid,CachedPage{{original},"101",false,0,0});chat->pageOrder<<cid;
        chat->channel="88";chat->render({quote});
        FixtureGateway::until([&]{return !chat->pages.contains(cid);});
        CHECK(!late && chat->rows.size()==1 && !chat->activity.poll.denied);
    }
    static void direct(Chat *chat,FixtureNetwork *http,FixtureGateway &ws) {
        int seq=2;
        auto dispatch=[&](const QString &kind,const Obj &payload){
            ws.send({{"op",0},{"t",kind},{"s",seq++},{"d",payload}});
        };
        auto until=FixtureGateway::until;
        CHECK(!chat->session->messageContent && chat->directChats.isEmpty());
        chat->editor->setPlainText("unsent server draft");
        auto first=http->demo.simulate({});
        const auto cid=first["channel_id"].toString(),mid=id(first);
        CHECK(cid=="20");
        dispatch("MESSAGE_CREATE",first);
        dispatch("MESSAGE_CREATE",first);
        until([&]{return chat->activity.unread.get("20")!=nullptr;});
        CHECK(chat->activity.unread.get("20")->n==1 && chat->directChats.size()==1);
        CHECK(chat->channel=="80001" && chat->editor->toPlainText()=="unsent server draft");
        CHECK(chat->destinations.get("20") && chat->destinations.get("20")->server=="dm");
        auto badge=chat->buttons.value("dm")->findChild<QLabel*>("badge");
        CHECK(badge && badge->text()=="1" && !badge->isHidden());
        CHECK(http->dmOpens.isEmpty() && !http->paths.contains("/channels/20/messages?limit=50"));

        // An invalid DM event must not reclassify a server channel or another peer.
        Obj bad=first;
        bad["id"]="90111";bad["channel_id"]="80001";dispatch("MESSAGE_CREATE",bad);
        bad["channel_id"]="31";bad["channel_type"]=3;dispatch("MESSAGE_CREATE",bad);
        bad.remove("channel_type");bad["author"]=chat->me;dispatch("MESSAGE_CREATE",bad);
        bad["author"]=Obj{{"id","42"},{"bot",true}};dispatch("MESSAGE_CREATE",bad);
        bad["author"]=Obj{{"id","42"},{"username","Someone else"}};
        bad["channel_id"]=cid;dispatch("MESSAGE_CREATE",bad);
        wait(60);
        CHECK(chat->directChats.size()==1 && titleOf(chat->directChats.value(cid))=="Nora");
        CHECK(chat->activity.unread.get("20")->n==1);

        chat->openAlert("dm",cid);
        until([&]{return chat->channel==cid && chat->rows.size()==1 && chat->editor->isEnabled();});
        CHECK(id(chat->rows.first())==mid && chat->heading->text()=="Nora");
        CHECK(chat->topicLabel->text().contains("User ID 2") && chat->editor->toPlainText().isEmpty());
        CHECK(chat->editor->placeholderText()=="Message @Nora" && chat->directTools->isVisible());
        CHECK(chat->voice->roomList->isHidden() && chat->voice->voiceHeader->isHidden());
        CHECK(chat->channelItems.size()==1 && http->dmOpens.isEmpty());
        chat->setReply(first);
        chat->editor->setPlainText("private reply ❤️");
        chat->sendButton->click();
        until([&]{return !chat->sending && chat->rows.size()==2;});
        CHECK(http->posts.size()==1 && http->posts.first()["message_reference"].toObject()["message_id"]==mid);
        CHECK(http->paths.contains("/channels/20/messages") && chat->editor->toPlainText().isEmpty());
        auto own=chat->rows.last();
        dispatch("MESSAGE_CREATE",own);
        auto next=http->demo.simulate({});
        dispatch("MESSAGE_CREATE",next);
        until([&]{return chat->rows.size()==3 && id(chat->rows.last())==id(next);});
        dispatch("MESSAGE_UPDATE",{{"id",id(next)},{"channel_id",cid},{"content","private edit"}});
        until([&]{return chat->rows.last()["content"]=="private edit";});
        dispatch("MESSAGE_REACTION_ADD",{{"channel_id",cid},{"message_id",id(next)},
                 {"user_id","2"},{"emoji",Obj{{"name","❤️"}}}});
        until([&]{return chat->rows.last()["reactions"].toArray().size()==1;});
        http->demo.history[cid].removeLast();
        dispatch("MESSAGE_DELETE",{{"id",id(next)},{"channel_id",cid}});
        until([&]{return chat->rows.size()==2;});
        capture(*chat->window(),"direct");

        chat->editor->setPlainText("draft for Nora");
        chat->recipientId->setText("1");chat->openDirect->click();
        chat->recipientId->setText("not an id");chat->openDirect->click();
        CHECK(http->dmOpens.isEmpty() && chat->channel==cid);
        chat->recipientId->setText(" 3 ");chat->openDirect->click();
        chat->openDirect->click();
        until([&]{return chat->channel=="21" && chat->editor->isEnabled();});
        CHECK(http->dmOpens==QStringList{"3"} && http->posts.size()==1);
        CHECK(chat->emptyPanel->isVisible() && chat->heading->text()=="kai");
        CHECK(chat->editor->toPlainText().isEmpty() && chat->recipientId->text().isEmpty());
        chat->editor->setPlainText("draft for kai");
        auto again=http->demo.simulate({});
        dispatch("MESSAGE_CREATE",again);
        until([&]{return id(chat->channels->item(0)->data(Qt::UserRole).toJsonObject())==cid;});
        CHECK(chat->channel=="21" && chat->editor->toPlainText()=="draft for kai");
        chat->openDm("2");
        until([&]{return chat->channel==cid && chat->editor->isEnabled();});
        CHECK(chat->editor->toPlainText()=="draft for Nora" && http->dmOpens.size()==1);
        CHECK(chat->rows.size()==3 && id(chat->rows.last())==id(again));
        http->dmOverride={{"id","88"},{"type",1},{"recipients",Array{Obj{{"id","5"}}}}};
        chat->openDm("4");
        until([&]{return chat->openDirect->isEnabled();});
        CHECK(!chat->directChats.contains("88") && chat->channel==cid);
        http->dmOverride={};http->dmDenied=true;chat->openDm("4");
        until([&]{return chat->notice->text().contains("Discord won’t");});
        CHECK(chat->editor->toPlainText()=="draft for Nora" && !chat->session->authPaused());
        http->dmDenied=false;http->lag=140;
        chat->openDm("4");chat->switchTo("10","80001");
        until([&]{return chat->openDirect->isEnabled() && chat->channel=="80001";});
        CHECK(!chat->directChats.contains("22") && chat->editor->toPlainText()=="unsent server draft");
        CHECK(chat->voice->rooms.size()==3 && chat->voice->voiceHeader->isVisible() && ws.states.isEmpty());
        CHECK(http->posts.size()==1 && ws.opens==1 && ws.identifies==1);
        const int oldEpoch=chat->epoch;
        chat->reload();
        until([&]{return chat->channel=="80001" && chat->editor->isEnabled() && chat->epoch>oldEpoch;});
        chat->buttons.value("dm")->click();wait();
        CHECK(chat->channelItems.size()==2 && chat->channel.isEmpty() && chat->emptyPanel->isVisible());
        CHECK(chat->directChats.size()==2 && !chat->directChats.value(cid).contains("content"));
        std::puts("PASS  Bot DMs, scoped history, live replies, edits, reactions, privacy errors and late opens");
    }
    enum Scenario { Call, Rejected, Changed, Invalid, Personal, ChatDenied, Resume, IntentDenied, NoServers, Direct };
    static void run(Scenario scenario){
        FixtureGateway ws;
        ws.calls=true;
        QWidget window;
        window.resize(980,620);
        window.setObjectName("root");
        auto http=new FixtureNetwork;
        auto session=new Session(&window,http);
        if(scenario==IntentDenied){session->messageContent=true;ws.intents=46721;}
        if(scenario==Call){
            http->demo.me["avatar"]="bot_photo";
            http->photos={{"/avatars/1/bot_photo.png",QColor("#a79016")},
                          {"/avatars/31/iris.png",QColor("#4951db")},
                          {"/avatars/31/slow.png",QColor("#da4477")},
                          {"/guilds/10/users/31/avatars/a_override.png",QColor("#21be91")}};
        }
        http->noServers=scenario==NoServers;
        bool login=false;
        session->login(scenario==Call?" Bot synthetic.test.credential ":"synthetic.test.credential",[&](Response r){login=r.ok();});
        FixtureGateway::until([&]{return login;});
        CHECK(session->nativeVoiceAvailable() && session->sharedGateway() && session->me.value("bot").toBool());
        CHECK(http->paths.size()==2 && http->paths.last()=="/gateway/bot");
        session->call("/users/@me/channels",[](Response r){CHECK(!r.ok());});
        session->call("/users/@me/channels",[](Response r){CHECK(!r.ok());},"POST",{{"recipient_id","1"}});
        session->call("/users/@me/channels",[](Response r){CHECK(!r.ok());},"POST",{{"recipient_id","2"},{"content","no"}});
        session->call("/users/@me/channels",[](Response r){CHECK(!r.ok());},"POST",{{"recipients",Array{"2","3"}}});
        session->call("/channels/20/call/ring",[](Response r){CHECK(!r.ok());},"POST");
        session->call("/channels/20/call/stop-ringing",[](Response r){CHECK(!r.ok());},"POST");
        session->call("/channels/20/messages",[](Response r){CHECK(!r.ok());},"POST",{{"content","synthetic.test.credential"}});
        CHECK(http->paths.size()==2);
        if(scenario==Resume)botOptions().setValue("voiceOptions/1/push",true);
        auto chat=new Chat(&window,session,[]{});
        chat->desk.audio->setChecked(false);chat->desk.popups->setChecked(false);
        box(&window)->addWidget(chat);window.show();wait(130);
        auto v=chat->voice;
        CHECK(v && !chat->live && chat->findChildren<QToolButton*>("voiceButton").size()==1);
        CHECK(v->enabled && v->link && !v->online && !v->toggle->isEnabled());
        CHECK(v->workerPath().endsWith("/xiscord-bot-audio"));
        CHECK(ws.opens==1 && ws.states.isEmpty());
        Obj ready{{"user",chat->me},{"session_id","private-session"},
                  {"resume_gateway_url","wss://gateway-us-east1-b.discord.gg/"}};
        if(scenario==Changed)ready["auth_token"]="private-replacement";
        if(scenario==Invalid)ready["user"]=Obj{{"id","555"},{"bot",true}};
        if(scenario==Personal)ready["user"]=Obj{{"id","1"},{"bot",false}};
        if(scenario==Rejected)ready["resume_gateway_url"]="wss://gateway.discord.gg.example.invalid";
        ws.ready(ready);
        if(scenario==Changed || scenario==Invalid || scenario==Personal){
            FixtureGateway::until([&]{return v->refused;});
            CHECK(!chat->live && !v->link && !v->enabled && ws.opens==1);
            CHECK(session->authPaused() && !chat->background.isActive() && !session->canCheckLogin());
            return;
        }
        FixtureGateway::until([&]{return v->online && chat->live;});
        CHECK(!chat->background.isActive() && ws.identifies==1);
        CHECK(chat->servers.contains("dm") && !http->paths.contains("/users/@me/channels"));
        CHECK(chat->icons->itemAt(0)->widget()==chat->buttons.value("dm"));
        if(scenario==NoServers){
            CHECK(chat->servers.size()==1 && chat->channel.isEmpty() && chat->server=="dm");
            CHECK(chat->directTools->isVisible() && chat->emptyPanel->isVisible() && v->voiceHeader->isHidden());
            http->noServers=false;
            for(int count:{200,201,401}){
                http->guildCount=count;
                chat->reload();
                FixtureGateway::until([&]{return chat->servers.size()==count+1 && chat->channel=="80001";});
                CHECK(chat->buttons.size()==count+1 && chat->buttons.contains(QString::number(9+count)));
                CHECK(http->paths.contains("/users/@me/guilds?limit=200&after=209"));
            }
            CHECK(http->paths.contains("/users/@me/guilds?limit=200&after=409"));
            http->repeatPage=true;chat->reload();
            FixtureGateway::until([&]{return chat->notice->text().contains("did not advance");});
            CHECK(chat->servers.size()==402);
            return;
        }
        CHECK(chat->server=="10" && chat->channel=="80001" && v->rooms.size()==3);
        if(scenario==Direct){direct(chat,http,ws);return;}
        if(scenario==Rejected || scenario==IntentDenied){
            const auto code=scenario==Rejected?4003:4014;
            soup_websocket_connection_close(ws.peer,code,nullptr);
            FixtureGateway::until([&]{return v->refused;});
            CHECK(!v->link && !v->isEnabled() && !v->worker && !chat->live);
            wait();CHECK(chat->background.isActive() && !v->button->isEnabled() && !v->roomList->isEnabled());
            CHECK(chat->notice->text().contains(QString::number(code)));
            v->button->click();v->startShared();wait();
            CHECK(ws.opens==1 && ws.identifies==1 && ws.states.isEmpty());
            return;
        }
        if(scenario==Resume){
            CHECK(v->push && !v->joinMuted);
            botOptions().remove("voiceOptions/1/push");
            ws.send({{"op",0},{"t","GUILD_CREATE"},{"s",37},{"d",Obj{}}});
            ws.send({{"op",7},{"d",QJsonValue::Null}});
            FixtureGateway::until([&]{return !chat->live;});
            CHECK(!v->online && chat->background.isActive());
            g_object_unref(ws.peer);ws.peer=nullptr;ws.opened=false;
            ws.resumeSeq=37;ws.host="gateway-us-east1-b.discord.gg";
            for(int i=0;i<210 && !ws.opened;++i)wait(50);
            CHECK(ws.opens==2 && ws.opened);
            ws.send({{"op",10},{"d",Obj{{"heartbeat_interval",41000}}}});
            FixtureGateway::until([&]{return ws.resumes==1;});
            ws.send({{"op",0},{"t","GUILD_CREATE"},{"s",38},{"d",Obj{{"id","10"},{"voice_states",
                Array{Obj{{"channel_id","99"},{"user_id","32"}}}}}}});
            ws.send({{"op",0},{"t","VOICE_STATE_UPDATE"},{"s",39},{"d",Obj{
                {"guild_id","10"},{"channel_id","99"},{"user_id","31"}}}});
            ws.send({{"op",0},{"t","CHANNEL_DELETE"},{"s",40},{"d",Obj{{"guild_id","10"},{"id","98"}}}});
            ws.send({{"op",0},{"t","CHANNEL_UPDATE"},{"s",41},{"d",Obj{{"guild_id","10"},{"id","99"},{"name","Renamed"}}}});
            ws.send({{"op",0},{"t","VOICE_SERVER_UPDATE"},{"s",42},{"d",Obj{
                {"guild_id","10"},{"endpoint","old.discord.media"},{"token","old-ticket"}}}});
            ws.send({{"op",0},{"t","RESUMED"},{"s",43},{"d",Obj{}}});
            FixtureGateway::until([&]{return v->online && chat->live;});
            CHECK(v->rooms.size()==2 && v->occupants.value("10").size()==2);
            CHECK(v->ticket.isEmpty() && !v->worker && !v->requested);
            CHECK(std::any_of(v->rooms.cbegin(),v->rooms.cend(),[](const auto &r){return r.channel=="99" && r.name=="Renamed";}));
            CHECK(ws.identifies==1 && ws.states.isEmpty() && !chat->background.isActive());
            ws.send({{"op",9},{"d",false}});
            FixtureGateway::until([&]{return v->refused;});
            CHECK(!v->link && !chat->live && !v->enabled);
            return;
        }
        if(scenario==ChatDenied){
            http->force=401;chat->refresh();
            FixtureGateway::until([&]{return session->authPaused();});
            CHECK(!v->link && !v->enabled && !chat->live && !chat->background.isActive());
            CHECK(!chat->poll.isActive() && chat->editor->isReadOnly());
            http->force=0;http->demo.me["bot"]=false;
            chat->manualRefresh();wait();
            CHECK(session->authPaused() && !session->canCheckLogin());
            return;
        }
        auto dispatch=[&](int seq,QString kind,Obj payload){
            ws.send({{"op",0},{"t",kind},{"s",seq},{"d",payload}});
        };
        dispatch(2,"CALL_CREATE",{{"channel_id","20"},{"ringing",Array{"1"}}});wait();
        CHECK(v->phase==P::Idle && v->roomList->count()==3 && ws.states.isEmpty());
        CHECK(v->roomList->item(0)->toolTip().startsWith("Join "));
        CHECK(v->roomList->item(0)->data(Qt::AccessibleTextRole).toString().startsWith("Join "));
        checkIcon(v->again);
        CHECK(v->roomList->parentWidget()==chat->middle);
        CHECK(v->roomList->y()>chat->channels->y() && v->roomList->isVisible());
        v->button->click();wait();CHECK(!v->roomList->isVisible());
        v->button->click();wait();CHECK(v->roomList->isVisible());
        capture(window,"join-voice");
        v->snapshot({{"id","10"},{"voice_states",Array{
            Obj{{"channel_id","99"},{"user_id","31"}}
        }},{"members",Array{
            Obj{{"nick","Iris"},{"user",Obj{{"id","31"},{"avatar","iris"}}}},
            Obj{{"user",Obj{{"id","32"},{"avatar","unused"}}}}
        }}});
        CHECK(v->occupants.value("10").size()==1);
        chat->editor->setPlainText("unsent draft");
        auto clickRoom=[&](QString cid){
            wait();
            QListWidgetItem *row=nullptr;
            for(int n=0;n<v->roomList->count();++n){
                auto item=v->roomList->item(n);
                if(item->data(Qt::UserRole).toString()==cid && item->data(Qt::UserRole+2).toString().isEmpty()){row=item;break;}
            }
            CHECK(row && v->roomList->isEnabled());
            v->roomList->scrollToItem(row);wait(10);
            auto area=v->roomList->viewport();const auto point=v->roomList->visualItemRect(row).center();
            CHECK(area->rect().contains(point));
            QMouseEvent press(QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(area,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(area,&release);wait(20);
        };
        auto join=[&]{clickRoom("99");};
        join();
        FixtureGateway::until([&]{return ws.states.size()==1;});
        auto request=ws.states.first();
        CHECK(request["channel_id"]=="99" && request["guild_id"]=="10" && !request["self_mute"].toBool());
        CHECK(v->phase==P::Joining && !v->muted && !v->worker);
        CHECK(v->audioMode()=="muted\n" && v->mic->isEnabled() && v->mic->accessibleName()=="Mute");
        // Give the UI synthetic worker events. The Rust test covers the actual encrypted transport.
        for(auto line:{"endpoint-normalized","endpoint-ok","resolved","voice-ws","voice-hello"})
            v->receiveWorker(line);
        v->receiveWorker("transport");wait();
        CHECK(v->phase==P::Waiting && !v->deadline.isActive() && !v->muted && v->audioMode()=="muted\n");
        capture(window,"waiting");
        v->receiveWorker("securing");
        CHECK(v->deadline.isActive() && v->audioMode()=="muted\n");
        v->receiveWorker("ready 1"); // Outdated workers never authorize capture.
        CHECK(v->phase==P::Waiting && v->audioMode()=="muted\n");
        CHECK(!v->requireCodes);
        v->receiveWorker("check 1 31 1 1 123456789012345678901234567890");
        v->receiveWorker("verified 1 123456789012345678901234567890");
        v->receiveWorker("encrypted 1 bad");
        v->receiveWorker("encrypted 2 123456789012345678901234567890");
        CHECK(v->phase==P::Waiting && v->challenge.isEmpty() && v->verifyButton->isHidden());
        CHECK(v->audioMode()=="muted\n");
        v->receiveWorker("encrypted 1 123456789012345678901234567890");wait();
        CHECK(v->labelSub->text().contains("Encrypted") && !v->labelSub->text().contains("Verified"));
        CHECK(v->privacyCode=="12345 67890 12345 67890 12345 67890");
        v->showOptions();wait();
        CHECK(!v->codesBox->isChecked() && !v->codesBox->isEnabled() && v->checkNow->isHidden());
        CHECK(v->callCode->isVisible() && v->callCode->text()==v->privacyCode);
        capture(*v->optionsPanel,"automatic-voice");
        v->optionsPanel->close();wait();
        CHECK(v->phase==P::Active && !v->muted && !v->deadline.isActive() && v->audioMode()=="talk 1\n" && v->securityGeneration==1);
        CHECK(v->mic->accessibleName()=="Mute" && v->labelSub->text().contains("Mic on"));
        CHECK(chat->editor->toPlainText()=="unsent draft" && chat->channel=="80001");
        CHECK(v->members.value("31")=="Iris");
        avatars(v,http);
        v->receiveWorker("speaking 31");v->receiveWorker("ping 21");wait();
        CHECK(v->strip->isVisible() && v->strip->parentWidget()==chat->middle);
        CHECK(v->labelTop->text()=="Voice connected" && v->roomList->count()==5);
        CHECK(v->roomList->item(0)->toolTip().startsWith("Move to "));
        CHECK(v->roomList->item(0)->data(Qt::AccessibleTextRole).toString().startsWith("Move to "));
        capture(window,"voice");
        chat->buttons.value("dm")->click();wait();
        CHECK(chat->server=="dm" && v->voiceHeader->isHidden() && v->strip->isVisible());
        CHECK(v->target.channel=="99" && v->phase==P::Active && ws.states.size()==1);
        chat->switchTo("10","80001");
        FixtureGateway::until([&]{return chat->channel=="80001" && chat->editor->isEnabled();});
        CHECK(chat->editor->toPlainText()=="unsent draft" && v->voiceHeader->isVisible());
        // Browsing text while connected must preserve the call and drafts.
        window.resize(1120,752);
        chat->channels->setCurrentItem(chat->channelItems.value("80007"));
        FixtureGateway::until([&]{return chat->channel=="80007" && !chat->rows.isEmpty();});
        wait(120);
        CHECK(v->phase==P::Active && v->target.channel=="99" && ws.states.size()==1);
        v->receiveWorker("speaking 31");wait();
        capture(window,"review");
        chat->channels->setCurrentItem(chat->channelItems.value("80001"));wait(90);
        CHECK(chat->editor->toPlainText()=="unsent draft");
        window.resize(980,620);
        chat->setCompact(true,false);window.resize(760,530);wait(100);capture(window,"compact");
        CHECK(v->labelTop->text()=="Connected" && !v->elapsed->isVisible() && v->labelSub->text()=="Mic on");
        window.resize(535,440);wait(100);
        CHECK(chat->hiddenSide && v->strip->isVisible() && !chat->middle->isVisible());
        capture(window,"folded");
        chat->sidebarToggle->click();wait(50);
        CHECK(!chat->hiddenSide && v->strip->isVisible() && v->strip->parentWidget()==chat->middle);
        chat->setCompact(false,false);window.resize(980,620);wait(100);
        chat->editor->clear();
        v->receiveWorker("first-rx");v->receiveWorker("first-tx");
        v->receiveWorker("securing");v->receiveWorker("group-reset");
        CHECK(v->phase==P::Waiting && v->audioMode()=="muted\n" && v->privacyCode.isEmpty());
        CHECK(v->deadline.isActive());
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        CHECK(v->phase==P::Waiting && v->deadline.isActive());
        v->receiveWorker("waiting");
        CHECK(v->phase==P::Waiting && !v->deadline.isActive());
        v->receiveWorker("securing");
        v->receiveWorker("group-restored");v->receiveWorker("encrypted 2 223456789012345678901234567890");
        CHECK(v->audioMode()=="talk 2\n" && !v->deadline.isActive() && v->securityGeneration==2);
        v->mic->click();
        FixtureGateway::until([&]{return ws.states.size()==2;});
        CHECK(v->muted && ws.states.last()["self_mute"].toBool());
        v->receiveWorker("securing");v->receiveWorker("group-retry");v->receiveWorker("encrypted 3 323456789012345678901234567890");
        CHECK(v->muted && v->audioMode()=="muted\n" && v->securityGeneration==3);
        const auto emojiRequests=http->emojiPaths.size();
        auto row=http->demo.request(route(chat->channel),"POST",{{"content","private ❤️ server <:wave:784> message"}},{}).data.toObject();
        row["guild_id"]="10";dispatch(3,"MESSAGE_CREATE",row);
        FixtureGateway::until([&]{return !chat->rows.isEmpty() && id(chat->rows.last())==id(row);});
        CHECK(ws.opens==1 && ws.identifies==1 && chat->live && !chat->poll.isActive());
        FixtureGateway::until([&]{return chat->rendered.contains(id(row));});
        auto body=chat->rendered.value(id(row))->findChild<QLabel*>("body");
        CHECK(body && body->text()=="private :heart: server :wave: message" && http->emojiPaths.size()==emojiRequests);
        diagnostics::show(chat);wait();
        auto panel=chat->findChild<QDialog*>("liveDiagnostics");
        CHECK(panel && panel->isVisible());
        auto trace=panel->findChild<QPlainTextEdit*>("liveTrace");
        CHECK(trace && trace->isReadOnly() && trace->toPlainText().contains("voice-first-rx"));
        CHECK(!trace->toPlainText().contains("1234567890") && !trace->toPlainText().contains("12345 67890"));
        CHECK(!trace->toPlainText().contains("synthetic") && !trace->toPlainText().contains("private"));
        capture(*panel,"trace");panel->close();wait();
        v->hangup->click();
        FixtureGateway::until([&]{return ws.states.size()==3;});
        CHECK(ws.states.last().value("channel_id").isNull() && ws.states.last().value("guild_id")=="10");
        auto confirm=[&](int seq){
            dispatch(seq,"VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id",QJsonValue::Null},{"user_id","1"}});
            FixtureGateway::until([&]{return v->awaitingLeave.isEmpty();});
        };
        confirm(4);
        CHECK(v->phase==P::Idle && v->online);
        join();
        FixtureGateway::until([&]{return ws.states.size()==4;});
        // A wrong guild or another user must never complete our allocation.
        dispatch(5,"VOICE_SERVER_UPDATE",{{"guild_id","11"},{"endpoint","127.0.0.1:33456"},{"token","private-ticket"}});
        dispatch(6,"VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id","99"},{"user_id","2"},{"session_id","private-voice"}});
        wait();CHECK(!v->worker && v->ticket.isEmpty() && v->sessionId.isEmpty());
        dispatch(7,"VOICE_SERVER_UPDATE",{{"guild_id","10"},{"endpoint","127.0.0.1:33456"},{"token","private-ticket"}});
        FixtureGateway::until([&]{return !v->ticket.isEmpty();});
        CHECK(!v->worker);
        dispatch(8,"VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id","99"},{"user_id","1"},{"session_id","private-voice"}});
        FixtureGateway::until([&]{return v->phase==P::Failed && ws.states.size()==5;});
        CHECK(v->detail.contains("Unrecognised") && !v->worker && v->ticket.isEmpty());
        confirm(9);
        // Match the reported order. Our own state comes first, then a
        // malformed allocation. Only a fixed reason may reach diagnostics.
        join();
        FixtureGateway::until([&]{return ws.states.size()==6;});
        dispatch(10,"VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id","99"},{"user_id","1"},{"session_id","private-session"}});
        FixtureGateway::until([&]{return !v->sessionId.isEmpty();});
        CHECK(!v->worker);
        dispatch(11,"VOICE_SERVER_UPDATE",{{"guild_id","10"},{"endpoint","wss://synthetic.discord.media:65536/"},{"token","private-ticket"}});
        FixtureGateway::until([&]{return v->phase==P::Failed && ws.states.size()==7;});
        CHECK(v->detail.contains("port") && !v->worker && v->ticket.isEmpty() && v->endpoint.isEmpty());
        confirm(12);
        // Mute while waiting in an otherwise empty room.
        join();
        FixtureGateway::until([&]{return ws.states.size()==8;});
        CHECK(!ws.states.last()["self_mute"].toBool());
        v->receiveWorker("transport");v->mic->click();
        FixtureGateway::until([&]{return ws.states.size()==9;});
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        CHECK(v->muted && v->audioMode()=="muted\n" && ws.states.last()["self_mute"].toBool());
        v->hangup->click();
        FixtureGateway::until([&]{return ws.states.size()==10;});
        confirm(13);
        // The optional session preference and push-to-talk override manual join.
        v->showOptions();wait();
        auto joinMuted=v->optionsPanel->findChild<QCheckBox*>("voiceJoinMuted");
        CHECK(joinMuted && !joinMuted->isChecked() && !v->push);
        CHECK(v->codesBox->isEnabled() && !v->codesBox->isChecked());
        capture(*v->optionsPanel,"voice-settings");
        v->codesBox->click();
        CHECK(v->requireCodes && botOptions().requireVoiceCodes("1") && !botOptions().requireVoiceCodes("2"));
        joinMuted->click();v->optionsPanel->close();wait();
        join();
        FixtureGateway::until([&]{return ws.states.size()==11;});
        v->receiveWorker("transport");
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        v->receiveWorker("verified 1 123456789012345678901234567890");
        CHECK(v->phase==P::Waiting);
        v->receiveWorker("check 1 31 1 1 invalid");
        CHECK(v->challenge.isEmpty());
        v->receiveWorker("check 1 31 1 1 123456789012345678901234567890");
        CHECK(v->phase==P::Waiting && !v->deadline.isActive() && v->verifyButton->isVisible());
        CHECK(!v->labelSub->text().contains("Verified") && v->privacyCode=="12345 67890 12345 67890 12345 67890");
        CHECK(v->audioMode()=="muted\n");
        v->showOptions();wait();
        CHECK(v->codesBox->isChecked() && !v->codesBox->isEnabled() && v->checkNow->isVisible());
        v->optionsPanel->close();wait();
        v->verifyButton->click();wait();
        CHECK(v->verificationPanel);
        capture(*v->verificationPanel,"verification");
        auto verifyInput=v->verificationPanel->findChild<QLineEdit*>("memberCode");
        CHECK(verifyInput && verifyInput->echoMode()==QLineEdit::Password);
        v->receiveWorker("mismatch 1 31");
        CHECK(v->mismatched && v->verificationPanel && v->audioMode()=="muted\n");
        v->receiveWorker("securing");
        CHECK(!v->verificationPanel && v->challenge.isEmpty() && v->verifyButton->isHidden());
        v->receiveWorker("check 2 31 1 1 223456789012345678901234567890");
        v->receiveWorker("encrypted 1 223456789012345678901234567890");
        v->receiveWorker("verified 1 123456789012345678901234567890");
        CHECK(v->phase==P::Waiting && v->audioMode()=="muted\n");
        v->receiveWorker("verified 1 223456789012345678901234567890");wait();
        CHECK(v->phase==P::Active && v->challenge.isEmpty() && v->labelSub->text().contains("Verified"));
        CHECK(v->muted && ws.states.last()["self_mute"].toBool() && v->audioMode()=="muted\n");
        v->hangup->click();
        FixtureGateway::until([&]{return ws.states.size()==12;});
        confirm(14);
        v->showOptions();wait();
        joinMuted=v->optionsPanel->findChild<QCheckBox*>("voiceJoinMuted");
        CHECK(joinMuted && joinMuted->isChecked());
        CHECK(v->codesBox->isEnabled() && v->codesBox->isChecked());
        v->codesBox->click();
        CHECK(!v->requireCodes && !botOptions().requireVoiceCodes("1"));
        joinMuted->click();v->pushBox->click();
        CHECK(!joinMuted->isEnabled() && v->push && !v->joinMuted);
        CHECK(botOptions().value("voiceOptions/1/push").toBool());
        CHECK(!botOptions().contains("voiceOptions/1/joinMuted"));
        CHECK(!botOptions().contains("voiceOptions/2/push"));
        v->optionsPanel->close();wait();
        join();
        FixtureGateway::until([&]{return ws.states.size()==13;});
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        CHECK(v->muted && ws.states.last()["self_mute"].toBool() && v->audioMode()=="muted\n");
        v->hangup->click();
        FixtureGateway::until([&]{return ws.states.size()==14;});
        confirm(15);
        v->showOptions();wait();v->pushBox->click();v->optionsPanel->close();wait();
        join();
        FixtureGateway::until([&]{return ws.states.size()==15;});
        CHECK(!ws.states.last()["self_mute"].toBool());
        dispatch(16,"VOICE_STATE_UPDATE",{{"guild_id","10"},{"channel_id","99"},{"user_id","1"},{"session_id","private-session"},{"mute",true}});
        FixtureGateway::until([&]{return v->blocked;});
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        CHECK(v->muted && v->audioMode()=="muted\n" && !v->mic->isEnabled());
        v->networkDrop();
        FixtureGateway::until([&]{return ws.states.size()==16;});
        confirm(17);
        CHECK(v->phase==P::Reconnecting);
        v->timeout();
        FixtureGateway::until([&]{return ws.states.size()==17;});
        CHECK(ws.states.last()["self_mute"].toBool());
        v->receiveWorker("encrypted 1 123456789012345678901234567890");
        CHECK(v->muted && v->audioMode()=="muted\n");
        v->hangup->click();
        FixtureGateway::until([&]{return ws.states.size()==18;});
        confirm(18);
        join();
        FixtureGateway::until([&]{return ws.states.size()==19;});
        v->receiveWorker("transport");v->receiveWorker("encrypted 1 123456789012345678901234567890");v->mic->click();
        FixtureGateway::until([&]{return ws.states.size()==20;});
        clickRoom("98");
        FixtureGateway::until([&]{return ws.states.size()==21;});
        CHECK(ws.states.last()["channel_id"].isNull() && !v->awaitingLeave.isEmpty());
        confirm(19);
        FixtureGateway::until([&]{return ws.states.size()==22;});
        CHECK(ws.states.last()["channel_id"]=="98" && ws.states.last()["self_mute"].toBool());
        v->hangup->click();FixtureGateway::until([&]{return ws.states.size()==23;});confirm(20);
        int seq=21;
        // Minimising while Discord still owes a leave acknowledgement must
        // mute the queued move, even after the window becomes visible again.
        for(bool before:{true,false}){
            join();v->receiveWorker("encrypted 1 123456789012345678901234567890");CHECK(v->audioMode()=="talk 1\n");
            clickRoom("98");CHECK(!v->awaitingLeave.isEmpty());
            if(before)v->minimise();
            confirm(seq++);
            if(!before)v->minimise();
            v->receiveWorker("encrypted 1 123456789012345678901234567890");
            CHECK(v->target.channel=="98" && v->audioMode()=="muted\n");
            v->hangup->click();confirm(seq++);
        }
        for(int mode=0;mode<3;++mode){
            join();v->receiveWorker("encrypted 1 123456789012345678901234567890");
            if(mode==1)v->mic->click();
            if(mode==2)v->deafen->click();
            v->end("Test failure");confirm(seq++);
            CHECK(v->again->isVisible());v->again->click();v->receiveWorker("encrypted 1 123456789012345678901234567890");
            CHECK(v->muted && v->deaf==(mode==2));
            CHECK(v->audioMode()==(mode==2?"deaf\n":"muted\n"));
            v->hangup->click();confirm(seq++);
        }
        // Rekey with a held key. A new ready event must not replay that hold.
        v->push=true;
        join();v->receiveWorker("transport");v->receiveWorker("encrypted 1 123456789012345678901234567890");
        v->held=true;v->muted=false;v->holdPulse.start();
        CHECK(v->audioMode()=="hold 1\n");
        v->receiveWorker("securing");
        CHECK(!v->held && !v->holdPulse.isActive() && v->muted);
        v->receiveWorker("encrypted 2 223456789012345678901234567890");
        CHECK(v->phase==P::Active && v->audioMode()=="muted\n");
        v->hangup->click();confirm(seq++);v->push=false;

        join();v->receiveWorker("transport");
        CHECK(!v->deadline.isActive());
        v->receiveWorker("securing");
        CHECK(v->deadline.isActive());
        v->deadline.start(100);
        v->receiveWorker("securing");
        CHECK(v->deadline.interval()==100);
        FixtureGateway::until([&]{return v->phase==P::Failed;});
        CHECK(v->detail.contains("encryption") && v->muted && !v->worker);
        confirm(seq++);
        std::puts("PASS  Voice setup timeout and push-to-talk across group changes");
        dispatch(seq++,"CHANNEL_UPDATE",{{"id","98"},{"guild_id","10"},{"name","Updated"},{"type",2}});
        FixtureGateway::until([&]{return v->roomList->count()==3 && v->roomList->item(0)->text()=="Updated";});
        dispatch(seq++,"CHANNEL_DELETE",{{"id","98"},{"guild_id","10"}});
        FixtureGateway::until([&]{return v->roomList->count()==2;});
        CHECK(chat->live && ws.opens==1 && ws.identifies==1);
        QTemporaryDir area;CHECK(area.isValid());
        CHECK(QDir(area.path()).mkdir("docs"));
        const auto path=area.path()+"/docs/file.txt";
        QFile source(path);
        CHECK(source.open(QIODevice::WriteOnly) && source.write("first-data")==10);
        source.close();
        CHECK(QFile::link(area.path()+"/docs",area.path()+"/alias"));
        CHECK(QFile::link(path,area.path()+"/final"));
        chat->chooseFiles({area.path()+"/alias/file.txt"});
        CHECK(chat->files.isEmpty() && !Attachment::open(area.path()+"/final"));
        CHECK(!Attachment::open("/proc/self/status"));
        chat->chooseFiles({path});
        CHECK(chat->files.size()==1);
        auto selected=chat->files.first();
        CHECK(source.open(QIODevice::WriteOnly) && source.write("after-data")==10);
        source.close();
        auto updated=Attachment::open(path);
        CHECK(updated && updated->digest!=selected->digest);
        CHECK(UploadDevice(selected).readAll()=="first-data");
        for(int attempt=0;attempt<2;++attempt){
            http->multipart.clear();
            bool done=false;
            session->call(route("77777"),[&](Response r){CHECK(r.ok());done=true;},
                          "POST",payload("attachment"),Uploads{selected});
            FixtureGateway::until([&]{return done;});
            CHECK(http->multipart.contains("first-data") && !http->multipart.contains("after-data"));
        }
        chat->cancel();
        std::puts("PASS  No path symlinks and identical preview, multipart upload and retry");
        history(chat,http);
        v->shutDown();
    }
};
struct AttachmentCheck {
    static void run() {
        for(int size:{0,2*65536+37}){
            QTemporaryFile file;
            QByteArray bytes(size,'z');
            if(size)bytes[65536]='t';
            CHECK(file.open() && file.write(bytes)==size && file.flush());
            auto copy=Attachment::open(file.fileName());
            CHECK(copy && copy->unchanged() && copy->size==size);
            CHECK(copy->digest==QCryptographicHash::hash(bytes,QCryptographicHash::Sha256));
        }
        auto http=new FixtureNetwork;
        Session session(nullptr,http);
        constexpr int limit=int(xc::preview_limit);
        for(int size:{0,1,65535,65536,65537,limit,limit+1}){
            http->originalBytes=QByteArray(size,'x');
            if(size)http->originalBytes[size-1]='!';
            bool done=false;
            session.download("https://cdn.discordapp.com/attachments/10/42/original.png",[&](QByteArray body){
                CHECK(!done && (size>limit?body.isEmpty():body==http->originalBytes));
                done=true;
            });
            FixtureGateway::until([&]{return done;});
        }
        std::puts("PASS  Single-pass file digests and bounded replies across chunk and preview limits");
        QTemporaryFile source;
        CHECK(source.open());
        const QByteArray reviewed="reviewed attachment bytes";
        CHECK(source.write(reviewed)==reviewed.size() && source.flush());
        struct stat original{};
        CHECK(::fstat(source.handle(),&original)==0);

        auto selected=Attachment::open(source.fileName());
        CHECK(selected && selected->size==reviewed.size() && selected->unchanged());
        CHECK(selected->digest==QCryptographicHash::hash(reviewed,QCryptographicHash::Sha256));

        auto pasted=Attachment::open(source.fileName(),&source);
        CHECK(pasted && pasted->digest==selected->digest);
        const QByteArray replacement(reviewed.size(),'X');
        CHECK(source.resize(0) && source.seek(0));
        CHECK(source.write(replacement)==replacement.size() && source.flush());
        const timespec times[2]{original.st_atim,original.st_mtim};
        CHECK(::futimens(source.handle(),times)==0);

        UploadDevice input(selected);
        CHECK(selected->unchanged() && input.readAll()==reviewed && UploadDevice(pasted).readAll()==reviewed);
        std::puts("PASS  Attachment snapshot resists same-size source replacement");
    }
};
static QByteArray readTrace(FILE *f){
    CHECK(std::ftell(f)>0 && std::ftell(f)<65536);
    std::rewind(f);
    char buf[65536];
    return QByteArray(buf,int(std::fread(buf,1,sizeof(buf),f)));
}
static void gifChecks(){
    // Two ordinary one-pixel frames, including an infinite source loop.
    const auto header=QByteArray::fromHex("47494638396101000100800000000000ffffff");
    const auto loop=QByteArray::fromHex("21ff0b4e45545343415045322e300301000000");
    const auto frame=QByteArray::fromHex("21f90400000000002c0000000001000100000202440100");
    const auto bytes=header+loop+frame+frame+";";
    auto parse=[](const QByteArray &b){return xc::gif_delays({b.constData(),size_t(b.size())});};
    CHECK(parse(bytes)==std::vector<int>({60,60}));
    auto ordinary=frame;
    ordinary[4]=12;
    CHECK(parse(header+ordinary+ordinary+";")==std::vector<int>({120,120}));
    CHECK(parse(header+loop+loop+frame+";").empty());
    CHECK(parse(header+frame.repeated(181)+";").empty());
    CHECK(parse(header+frame.left(7)+";").empty());
    auto canvas=header;
    canvas[6]=0;canvas[7]=4;canvas[8]=0;canvas[9]=4;
    CHECK(parse(canvas+frame.repeated(46)+";").empty());
    CHECK(parse(canvas+frame.repeated(45)+";").size()==45);
    auto f=decodeFrame(bytes,true);
    if(f.image.isNull() && !QImageReader::supportedImageFormats().contains("gif"))return;
    CHECK(!f.image.isNull() && !f.animation.isEmpty());
    QScrollArea view;
    Media media(&view,nullptr,nullptr);
    auto t=new Tile(&media,{"demo.gif"},"demo.gif",true);
    view.setWidget(t);
    view.show();wait();
    t->present(f);
    media.click(t);
    CHECK(media.playing==t);
    wait(30);
    CHECK(media.playing==t);
    StoreCheck::until([&]{return !media.playing;});
    media.click(t);media.stop();media.click(t);
    wait(10);CHECK(media.playing==t);
    media.budget=0;media.checkPressure();
    CHECK(!media.playing && media.conserving);
    media.budget=1000;media.checkPressure();t->present(f);
    media.click(t);view.hide();wait(10);
    CHECK(!media.playing);
}
static void stateChecks(){
    QTemporaryDir root;
    CHECK(root.isValid());
    const auto parent=root.filePath("shared"),path=parent+"/bot",moved=parent+"/original";
    CHECK(QDir().mkdir(parent) && !::chmod(qPrintable(parent),0777));
    CHECK(!BotState(path).valid() && !QFileInfo::exists(path));
    CHECK(!::chmod(qPrintable(parent),0700));
    CHECK(QFile::link(parent,root.filePath("alias")));
    CHECK(!BotState(root.filePath("alias/bot")).valid());
    CHECK(!BotState(parent+"/../other").valid());
    const auto push="voiceOptions/12345/push";
    QByteArray bytes;
    QString name;
    {
        BotState state(path);
        CHECK(state.acquire() && !BotState(path).acquire());
        CHECK(QDir().rename(path,moved) && !::mkdir(qPrintable(path),0700));
        state.setValue(push,true);
        state.setValue("uiScale",110);
        CHECK(state.status()==QSettings::NoError);
        CHECK(!QFileInfo::exists(path+"/options.ini"));
        CHECK(!state.requireVoiceCodes("12345") && !state.setVoiceCodes("../12345",true));
        CHECK(state.setVoiceCodes("12345",true) && state.requireVoiceCodes("12345"));
        CHECK(!state.requireVoiceCodes("678") && !QFileInfo::exists(path+"/voice-codes-12345"));
        auto out=state.newLog(name);
        CHECK(out && std::fputs("XC-DIAG +0ms start\n",out)>=0);
        CHECK(!std::fclose(out) && !QFileInfo::exists(path+"/"+name));
        CHECK(state.latestLog(bytes) && bytes.startsWith("XC-DIAG"));
        CHECK(!::link(qPrintable(moved+"/"+name),qPrintable(path+"/link")));
        CHECK(!state.latestLog(bytes));
        CHECK(QFile::remove(path+"/link"));
        CHECK(QFile::resize(moved+"/"+name,maxLogBytes+1) && !state.latestLog(bytes));
        CHECK(QFile::remove(moved+"/"+name));
        CHECK(!::mkfifo(qPrintable(moved+"/bot-pipe.log"),0600) && !state.latestLog(bytes));
        CHECK(QFile::link(moved+"/options.ini",moved+"/bot-alias.log") && !state.latestLog(bytes));
    }
    const auto ini=moved+"/options.ini";
    {
        QSettings previous(ini,QSettings::IniFormat);
        CHECK(previous.value(push).toBool() && previous.value("uiScale").toInt()==110);
        previous.setValue("voiceOptions/678/push",true);
        previous.sync();
        CHECK(previous.status()==QSettings::NoError);
    }
    {
        BotState state(moved);
        CHECK(state.acquire() && state.value(push).toBool() && state.value("voiceOptions/678/push").toBool());
        CHECK(state.requireVoiceCodes("12345") && state.setVoiceCodes("12345",false));
        CHECK(!state.requireVoiceCodes("12345"));
        CHECK(QFile::link(ini,moved+"/voice-codes-12345"));
        CHECK(state.requireVoiceCodes("12345") && !state.setVoiceCodes("12345",false));
        CHECK(!::link(qPrintable(ini),qPrintable(path+"/link")));
        state.setValue(push,false);
        CHECK(state.status()==QSettings::AccessError);
    }
    CHECK(!BotState(moved).acquire());
    CHECK(QFile::remove(path+"/link"));
    CHECK(!::chmod(qPrintable(ini),0644) && !BotState(moved).acquire());
    CHECK(QFile::link(ini,path+"/options.ini") && !BotState(path).acquire());
}
int main(int argc,char **argv){
    stateChecks();
    std::setvbuf(stdout,nullptr,_IOLBF,0);
    QTemporaryDir home;
    CHECK(home.isValid());
    for(auto key:{"XDG_DATA_HOME","XDG_CONFIG_HOME","XDG_CACHE_HOME"})qputenv(key,home.path().toUtf8());
    qputenv("XDG_STATE_HOME",home.path().toUtf8()+"/state");
    const auto originalScale=qgetenv("QT_SCALE_FACTOR");
    qunsetenv("QT_SCALE_FACTOR");
    CHECK(botOptions().acquire());
    botOptions().setValue("uiScale",125);applyInterfaceScale();
    CHECK(qgetenv("QT_SCALE_FACTOR")=="1.25");
    botOptions().setValue("uiScale",9999);CHECK(interfaceScale()==100);
    botOptions().remove("uiScale");
    if(originalScale.isNull())qunsetenv("QT_SCALE_FACTOR");else qputenv("QT_SCALE_FACTOR",originalScale);
    qputenv("PULSE_SERVER","unix:"+home.path().toUtf8()+"/no-audio");
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc,argv);
    QTimer::singleShot(60000,&app,[]{
        auto dialog=QApplication::activeModalWidget();
        std::fprintf(stderr,"Timeout after %d checks. Active dialog: %s\n",checks,
                     dialog?qPrintable(dialog->windowTitle()):"none");
        std::abort();
    });
    app.setQuitOnLastWindowClosed(false);configure(app);
    app.setApplicationVersion(xiscordVersion);
    AttachmentCheck::run();
    gifChecks();
    VoiceCheck::emoji();VoiceCheck::testLogin();VoiceCheck::preview();
    auto stream=std::tmpfile(),duplicate=std::tmpfile();
    CHECK(stream && duplicate);
    diagnostics::start(stream,duplicate,true);
    diagnostics::event(diagnostics::Event::SharedGateway);
    StoreCheck::run();StoreCheck::keyring();
    VoiceCheck::denied();
    for(auto scenario:{VoiceCheck::Direct,VoiceCheck::Call,VoiceCheck::Rejected,VoiceCheck::ChatDenied,VoiceCheck::Personal,VoiceCheck::IntentDenied,VoiceCheck::NoServers,
                       VoiceCheck::Changed,VoiceCheck::Invalid,VoiceCheck::Resume}){
        std::printf("Running bot scenario %d\n",int(scenario));
        VoiceCheck::run(scenario);wait();
    }
    diagnostics::start(nullptr);
    auto data=readTrace(stream);CHECK(data==readTrace(duplicate));
    std::fclose(stream);std::fclose(duplicate);
    for(auto label:{"voice-group-reset","voice-group-retry","voice-group-restored","voice-securing",
                    "voice-endpoint-normalized","voice-endpoint-ok","voice-resolved","voice-websocket",
                    "voice-endpoint-port","shared-gateway","gateway-ready","chat-live","voice-joining","voice-left","voice-first-rx",
                    "voice-first-tx","gateway-closed close=4014","voice-endpoint-domain","gateway-closed close=4003",
                    "gateway-invalid-resume-host","gateway-account-mismatch","gateway-login-changed","gateway-resumed",
                    "gateway-invalid-session","gateway-stopped","chat-paused","gateway-handshake http=200","voice-ready"})
        CHECK(data.contains(label));
    for(auto secret:{"synthetic","private","Nora","discord","Authorization","33445566778899","127.0.0.1","ticket","repair","/"})
        CHECK(!data.contains(secret));
    CHECK(data.count(" gateway-identify")==15 && data.count(" gateway-opening")==16 && data.count(" gateway-retry")==1);
    if(qEnvironmentVariableIsSet("XC_FIXTURE_TRACE"))std::fwrite(data.constData(),1,data.size(),stdout);
    QThreadPool::globalInstance()->waitForDone();
    std::printf("PASS  %d bot checks with local fixtures. No external account.\n",checks);
}
