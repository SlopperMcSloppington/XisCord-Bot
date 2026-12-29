// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
#include "profile.hpp"
#include <sys/stat.h>
#include <utility>
#include <unistd.h>

Draft Chat::draft() const {
    return {editor->toPlainText(),files,reply,pastes,selectedMentions};
}
void Chat::savePlace() {
    if(channel.isEmpty() || resuming || rows.isEmpty() || restoring) return;
    auto key=channel.toStdString();
    if(following && !detached) {places.erase(key);return;}
    const auto top=bar()->value();
    for(const auto &m:std::as_const(rows)) {
        auto row=rendered.value(id(m));
        if(!row || row->isHidden() || row->y()+row->height()<=top) continue;
        if(row->y()<top+thread->viewport()->height()) places.put(key,{id(m),row->y()-top});
        break;
    }
}
void Chat::displayAt(const Rows &page,const ReadingPlace &place) {
    following=false;
    detached=!page.isEmpty() && earlier(id(page.last()),latest);
    places.erase(channel.toStdString());
    jump->setText("Jump to latest ↓");jump->show();
    materialize(page,false,place.message,place.offset);
}
static bool containsMessage(const Rows &page,QString mid) {
    return std::any_of(page.cbegin(),page.cend(),[&](const Obj &m){return id(m)==mid;});
}
bool Chat::restorePlace(const Rows &page) {
    auto saved=places.get(channel.toStdString());
    if(!saved) return false;
    const auto place=*saved;
    if(containsMessage(page,place.message)) {displayAt(page,place);return true;}
    if(page.size()<xc::page_size || !earlier(place.message,id(page.first()))) {
        places.erase(channel.toStdString());return false;
    }
    // Keep the fresh live cursor separate from the older reading window.
    resuming=true;following=false;enable(false);
    const int key=epoch;
    session->call(route(channel)+"?limit=50&around="+place.message,[=](Response r) {
        if(key!=epoch || !resuming) return;
        resuming=false;
        if(r.kind=="retry") {
            activity.poll.failed(false,true);
            if(!session->delay()) networkOk=false;
            status(r.error+" Retrying automatically.");paintCounts();schedule();return;
        }
        auto around=ordered(r.data.toArray(),channel);
        enable(!sending);
        if(r.ok() && containsMessage(around,place.message)) {
            older=true;
            displayAt(around,place);
        } else {
            places.erase(channel.toStdString());
            if(r.denied()) {enable(false);activity.poll.failed(true,true);status(r.error);return;}
            following=true;render(page);markRead();
        }
        schedule();
    });
    return true;
}
void Chat::discardPage(QString cid) {pageOrder.removeAll(cid);pages.remove(cid);}
void Chat::clearPages() {pageOrder.clear();pages.clear();}
void Chat::cachePage() {
    if(channel.isEmpty() || rows.isEmpty() || detached || lowMemory || media->underPressure() ||
       !activity.poll.can_revise() || activity.poll.full) return;
    discardPage(channel);
    const auto start=qMax(0,rows.size()-xc::page_size);
    auto page=rows.mid(start);
    // A bounded data-only cache. Widgets and decoded images are never retained.
    int cost=0;
    for(const auto &m:page) {
        cost+=QJsonDocument(m).toJson(QJsonDocument::Compact).size();
        if(cost>512*1024) return;
    }
    while(pageOrder.size()>=3) discardPage(pageOrder.first());
    pageOrder<<channel;
    pages.insert(channel,{page,latest,older || start>0,QDateTime::currentMSecsSinceEpoch(),cost});
}
bool Chat::restorePage() {
    if(!pages.contains(channel)) return false;
    auto page=pages.take(channel);
    pageOrder.removeAll(channel);
    if(lowMemory || media->underPressure() || QDateTime::currentMSecsSinceEpoch()-page.stamp>30000 ||
       activity.unread.get(channel.toStdString())) return false;
    if(session->demo) {
        const auto &all=session->demo->history[channel];
        if(page.rows!=all.mid(qMax(0,all.size()-xc::page_size))) return false;
    }
    auto saved=places.get(channel.toStdString());
    if(saved && !containsMessage(page.rows,saved->message)) return false;
    latest=page.latest;older=page.older;
    enable(!sending);status();
    if(!restorePlace(page.rows)) {render(std::move(page.rows));markRead();}
    return true;
}
void Chat::updateBudget() {
    if(media->conserving || lowMemory) {clearPages();dropSpares();}
    if(rows.size()<=rowLimit()) return;
    auto ids=visibleIds();
    auto limit=rowLimit();
    int begin=rows.size()-limit;
    if(!following && !ids.isEmpty()) {
        for(int i=0;i<rows.size();++i) if(id(rows.at(i))==ids.first()) {
            begin=qBound(0,i-8,begin);break;
        }
    }
    if(begin+limit<rows.size()) {detached=true;jump->setText("Jump to latest ↓");jump->show();}
    if(begin>0) older=true;
    render(rows.mid(begin,limit),!following);
}
