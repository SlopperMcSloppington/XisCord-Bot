// SPDX-License-Identifier: GPL-3.0-only
// Offline handler benchmarks. Do not use timing thresholds in correctness tests.
#include "window.hpp"
#include "voice/controller.hpp"
#include <QtCore/qcryptographichash.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool ok) {
    if(!ok) {std::fputs("Invalid benchmark fixture\n",stderr);std::abort();}
}
void settle(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    loop.exec();
}
// Warm up once. Include synchronous widget changes and any scheduled room
// refresh, excluding time spent waiting for timers and the display server.
template<class Run>
void measure(const char *name,int count,Run run) {
    std::array<double,7> times{};
    QElapsedTimer clock;
    for(int pass=-1;pass<int(times.size());++pass) {
        clock.start();
        for(int i=0;i<count;++i)run(i);
        const auto ns=clock.nsecsElapsed();
        if(pass>=0)times[pass]=ns/(1000.0*count);
        settle(10);
    }
    std::sort(times.begin(),times.end());
    std::printf("PERF %s %.3f us/event\n",name,times[times.size()/2]);
}
}

struct VoiceCheck {
    static void run(Chat *chat){
        auto v=chat->voice;
        require(chat->session->demo && !v->worker && !v->link);
        v->rooms.clear();
        v->roomsGuild=chat->server;
        for(int i=0;i<32;++i)
            v->rooms.append({chat->server,QString::number(100+i),QString("Voice %1").arg(i),i,0});
        v->target=v->rooms.first();
        v->phase=VoiceController::Phase::Active;
        v->members.insert(v->user,"You");
        for(int i=0;i<15;++i) {
            const auto uid=QString::number(300+i);
            v->members.insert(uid,QString("Member %1").arg(i));
        }
        v->draw();v->showPeople();settle(50);
        v->refreshRooms();
        require(v->roomList->count()==38 && v->people->count()==16);
        measure("speaking",160,[&](int i){
            v->receiveWorker(i%2?"speaking 300":"speaking 301");
            // Model distinct activity ticks, without measuring their 100 ms delay.
            if(v->redrawRooms.isActive())v->refreshRooms();
        });
        require(v->speaking.contains("300"));
        v->peoplePanel->close();
        v->phase=VoiceController::Phase::Idle;
        v->resetPeople();v->draw();settle(30);

        const QString mixed="Hello ❤️ <:party_blob:123> 👩🏽‍💻 ||hidden words|| ";
        auto message=[&](int n) {
            const QString text=(n%3==0?mixed:QString("Channel update ")) + QString::number(n);
            return Obj{{"id",QString::number(n)},{"channel_id",chat->channel},{"content",text},
                       {"timestamp","2026-12-30T12:00:00Z"},{"author",chat->me}};
        };
        Rows rows;
        int seq=10000;
        for(int i=0;i<xc::max_rows;++i)rows.append(message(seq++));
        chat->following=true;chat->detached=false;
        chat->render(std::move(rows));settle(80);
        chat->findPanel->show();settle(30);
        measure("search",80,[&](int i){
            chat->findText->setText(QString("unmatched%1").arg(i));
        });
        require(chat->matches.isEmpty());
        chat->findText->setText(":heart:");
        require(chat->matches.size()==xc::max_rows/3);
        chat->findText->clear();chat->findPanel->hide();settle(50);
        chat->bottom();settle(50);
        require(chat->following && chat->rows.size()==xc::max_rows);
        measure("append",40,[&](int){
            chat->addMessages({message(seq++)});
        });
        require(chat->rows.size()==xc::max_rows && id(chat->rows.constLast())==QString::number(seq-1));
        std::printf("PERF desktop_rss %d KiB\n",rssKiB());

        Obj reaction=message(seq++),heart{{"name","❤️"}};
        Array badges;
        for(const auto &glyph:{"❤️","👍","😂","😄","🔥","🚀","✅","💬"})
            badges.append(Obj{{"emoji",Obj{{"name",glyph}}},{"count",2},{"me",false}});
        reaction["reactions"]=badges;
        const auto mid=id(reaction);
        chat->render({reaction});settle(40);
        require(chat->rendered.contains(mid));
        measure("reaction",40,[&](int i){
            chat->applyReaction(mid,heart,i%2==0,false);
        });
        require(chat->rows.constLast().value("reactions").toArray().first().toObject().value("count").toInt()==2);

        QTemporaryFile file;
        require(file.open());
        const QByteArray payload(4*1024*1024,'z');
        require(file.write(payload)==payload.size() && file.flush());
        const auto expected=QCryptographicHash::hash(payload,QCryptographicHash::Sha256);
        measure("attachment_4MiB",3,[&](int){
            auto copy=Attachment::open(file.fileName());
            require(copy && copy->digest==expected && copy->unchanged());
        });
    }
};

int main(int argc,char **argv) {
    QTemporaryDir home;
    require(home.isValid());
    for(auto key:{"XDG_DATA_HOME","XDG_CONFIG_HOME","XDG_CACHE_HOME","XDG_STATE_HOME"})
        qputenv(key,home.path().toUtf8());
    qputenv("PULSE_SERVER","unix:"+home.path().toUtf8()+"/no-audio");
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);configure(app);
    Window login;
    login.show();settle(50);
    auto open=login.findChild<QPushButton*>("preview");
    require(open!=nullptr);
    open->click();settle(320);
    require(login.chat && login.chat->session->demo);
    VoiceCheck::run(login.chat);
}
