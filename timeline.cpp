// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
void Chat::denyHistory(QString error) {
    // Retire concurrent page, scroll and revision callbacks before clearing
    // rows. A later successful full refresh may re-enable the channel.
    ++epoch;
    poll.stop();revisions.stop();
    loading=resuming=revising=restoring=older=detached=false;
    activity.poll={};activity.poll.failed(true,true);
    discardPage(channel);places.erase(channel.toStdString());
    latest.clear();reply={};following=true;
    media->stop();resetView();render({});enable(false);updateContext();
    jump->hide();mentionList->hide();
    for(auto dialog:findChildren<QDialog*>())
        if(dialog->property("historyChannel").toString()==channel)dialog->reject();
    status(error+" Auto-refresh paused. F5 to retry.");
}
void Chat::readHistory(QString path,Done done,bool retried) {
    const int key=epoch;
    const auto requested=channel;
    const auto version=historyVersion;
    session->call(path,[=](Response r){
        if(key!=epoch){
            // A navigation may have cached the previous channel while
            // its permission check was still in flight.
            if(r.denied() && channel!=requested)discardPage(requested);
            return;
        }
        if(r.denied()){denyHistory(r.error);return;}
        if(r.ok() && version!=historyVersion){
            // A newer Gateway edit or deletion won the race. Never render
            // the older HTTP snapshot. Bound retries on a busy channel.
            if(retried){done({{},"Messages changed during loading.","retry"});return;}
            QTimer::singleShot(150,this,[=]{if(epoch==key)readHistory(path,done,true);});
            return;
        }
        done(std::move(r));
    });
}
void Chat::refresh() {
    if(sending || session->authPaused()) return;
    if(channel.isEmpty()) {
        if(server.isEmpty()) reload();
        else chooseServer(server);
        return;
    }
    ++epoch;
    poll.stop();revisions.stop();
    loading=restoring=revising=resuming=false;
    activity.poll={};
    activity.poll.full=true;
    status("Loading messages…");
    updateMessages();
}
void Chat::schedule() {
    if(session->demo || session->authPaused() || sending || resuming || channel.isEmpty()) return;
    auto &p=activity.poll;
    // On a shared Gateway, only fetch on a dispatch, catch-up, or failure. Keep the
    // normal revision checks, and restore ordinary polling during an outage.
    if(!session->sharedGateway() || !live || p.full || p.backoff || session->delay()) {
        if(int delay=p.schedule(session->delay())) poll.start(delay);
    }
    resumeVisibleChecks();
}
void Chat::resumeVisibleChecks() {
    if(!session->demo && !session->authPaused() && !sending && !resuming && !channel.isEmpty() && thread->viewport()->isVisible() &&
       !window()->isMinimized() && activity.poll.can_revise() && !revisions.isActive()) revisions.start();
}
void Chat::nudge() {
    if(session->demo || session->authPaused() || sending || channel.isEmpty()) return;
    if(live && session->sharedGateway() && !activity.poll.busy && !poll.isActive() && activity.poll.can_revise()){
        poll.start(qMax(80,session->delay()));return;
    }
    if(int ms=activity.poll.nudge(poll.remainingTime(),session->delay())) poll.start(ms);
}
void Chat::updateMessages() {
    if(session->authPaused() || channel.isEmpty() || sending || resuming) return;
    if(session->delay()) {schedule();return;}
    auto action=activity.poll.begin();
    if(action!=xc::Poll::Wait) requestPage(action==xc::Poll::History);
}
void Chat::requestPage(bool full) {
    QString after=full?QString():latest;
    QString path=str(xc::page_route(channel.toStdString(),after.toStdString(),false,xc::page_size));
    readHistory(path,[=](Response r){
        auto &state=activity.poll;
        if(!r.ok() || !r.data.isArray()) {
            state.failed(false,full);
            poll.stop();revisions.stop();
            auto error=r.ok()?QString("Invalid message list."):r.error;
            if(!session->delay()) networkOk=false;
            updateConnection();
            status(error+" Retrying automatically.");
            schedule();return;
        }
        bool again=state.complete();
        networkOk=true;
        auto data=r.data.toArray();
        auto batch=ordered(data,channel,after);
        if(batch.size()>xc::page_size) batch=batch.mid(batch.size()-xc::page_size);
        reconcileSend(batch);
        if(full) {
            older=data.size()>=xc::page_size;
            following=true;detached=false;
            latest=batch.isEmpty()?QString():id(batch.last());
            if(auto count=activity.unread.get(channel.toStdString())) {
                divider=str(count->first);
            }
            activity.remember(channel.toStdString(),latest.toStdString());
            jump->hide();
            enable(true);
            status(failures.contains(channel)?failures.take(channel):QString());
            if(!restorePlace(batch)) {render(batch);markRead();}
            channelWelcome();
        } else {
            if(notice->text().endsWith("Retrying automatically.") || (!batch.isEmpty() && notice->text()=="No messages to show.")) status();
            for(auto &m:batch) m["channel_id"]=channel;
            incomingBatch(batch,server);
            if(!batch.isEmpty()) addMessages(batch);
        }
        updateConnection();schedule();
        if(again || (live && session->sharedGateway() && !full && data.size()>=xc::page_size && !batch.isEmpty())) nudge();
    });
}
void Chat::showJump(bool unread) {
    // Keep the unread notification visible even when the action is icon-only.
    const QString title=unread?"New messages · Jump to latest":"Jump to latest";
    jump->setAccessibleName(title);jump->setToolTip(title);
    jump->setText(unread?"New messages":"");
    jump->show();
}
void Chat::bottom() {
    places.erase(channel.toStdString());
    if(detached || resuming) {refresh();return;}
    following=true;jump->hide();
    bar()->setValue(bar()->maximum());markRead();
}
void Chat::addMessages(Rows batch) {
    int limit=rowLimit();
    if(batch.isEmpty()) return;
    emptyPanel->hide();
    latest=id(batch.last());
    // A POST can finish before the poll sees its message. Merge by ID
    // so a concurrent incoming message cannot be skipped or duplicated.
    if(!rows.isEmpty() && !earlier(id(rows.constLast()),id(batch.constFirst()))) {
        QSet<QString> existing;
        for(const auto &m:rows) existing.insert(id(m));
        batch.erase(std::remove_if(batch.begin(),batch.end(),[&](const Obj &m){return existing.contains(id(m));}),batch.end());
        if(batch.isEmpty()) return;
    }
    if(detached || (!following && batch.size()+rows.size()>limit)) {
        detached=true;showJump();return;
    }
    if(!following)showJump(true);
    // An ordered append keeps every existing visible row and its predecessor
    // intact. Reuse the scrolling path instead of diffing two entire pages.
    // Use the full merge for overlapping IDs and cuts into the painted range.
    const bool visible=thread->isVisible() && !window()->isMinimized();
    const int trim=qMax(0,rows.size()+batch.size()-limit);
    const bool canAppend=visible?(trim==0 || trim<firstPaint):deferredTail;
    if(canAppend && following && findPanel->isHidden() && !rows.isEmpty() &&
       batch.size()<=limit && earlier(id(rows.constLast()),id(batch.constFirst()))){
        if(trim){
            for(int i=0;i<trim;++i){
                const auto mid=id(rows.at(i));
                heights.remove(mid);reveals.remove(mid);shownFiles.remove(mid);
            }
            rows.remove(0,trim);older=true;
            if(visible){
                firstPaint-=trim;lastPaint-=trim;
                // The first retained message can no longer be grouped.
                heights.remove(id(rows.constFirst()));
            }
        }
        searchLines.clear();
        rows+=batch;
        if(visible)materialize(rows,false);
        return;
    }
    Rows next=rows+batch;
    if(!rows.isEmpty() && earlier(id(batch.first()),id(rows.last())))
        std::sort(next.begin(),next.end(),[](const Obj &a,const Obj &b){return earlier(id(a),id(b));});
    if(next.size()>limit) {older=true;next.remove(0,next.size()-limit);}
    render(next,!following);
}
bool Chat::eventFilter(QObject *obj,QEvent *event) {
    if(event->type()==QEvent::Hide) revisions.stop();
    if(event->type()==QEvent::Show) resumeVisibleChecks();
    if(event->type()==QEvent::Resize || event->type()==QEvent::Show) queueViewport();
    if(obj==thread->viewport() && event->type()==QEvent::Wheel) {
        int delta=static_cast<QWheelEvent*>(event)->angleDelta().y();
        if(delta>0 && bar()->value()==0) loadOlder();
        if(delta<0 && bar()->value()==bar()->maximum() && detached) loadNewer();
    }
    return false;
}
void Chat::loadOlder() {
    if(loading || restoring || !older || rows.isEmpty() || sending || !editor->isEnabled() || session->delay()) return;
    loading=true;
    auto first=id(rows.first());
    // Retain at least half of a 50-row window when paging in economy mode.
    int requested=qMin(xc::page_size,rowLimit()/2);
    auto path=str(xc::page_route(channel.toStdString(),first.toStdString(),true,requested));
    readHistory(path,[=](Response r){
        loading=false;
        if(!r.ok() || !r.data.isArray()) {status(r.ok()?"Unable to load older messages.":r.error);return;}
        if(rows.isEmpty() || id(rows.first())!=first || bar()->value()>thread->height()) return;
        auto data=r.data.toArray();
        auto batch=ordered(data,channel);
        while(!batch.isEmpty() && !earlier(id(batch.last()),first)) batch.removeLast();
        older=!batch.isEmpty() && data.size()>=requested;
        if(batch.size()>rowLimit()/2) batch=batch.mid(batch.size()-rowLimit()/2);
        if(batch.isEmpty()) return;
        following=false;
        Rows next=batch+rows;
        int limit=rowLimit();
        if(next.size()>limit) {
            next.resize(limit);detached=true;
            showJump();
        }
        render(next,true);
    });
}

void Chat::loadNewer() {
    if(loading || restoring || !detached || rows.isEmpty() || sending || !editor->isEnabled() || session->delay()) return;
    const auto cursor=id(rows.constLast());
    const int requested=qMin(xc::page_size,rowLimit()/2);
    loading=true;
    auto path=str(xc::page_route(channel.toStdString(),cursor.toStdString(),false,requested));
    readHistory(path,[=](Response r){
        loading=false;
        if(!r.ok() || !r.data.isArray()) {status(r.ok()?"Unable to load newer messages.":r.error);return;}
        if(!detached || rows.isEmpty() || cursor!=id(rows.constLast()) || bar()->maximum()-bar()->value()>thread->height()) return;
        auto data=r.data.toArray();
        auto batch=ordered(data,channel,cursor);
        const int limit=rowLimit();
        const bool clipped=batch.size()>limit/2;
        if(clipped) batch.resize(limit/2);
        const auto end=batch.isEmpty()?cursor:id(batch.constLast());
        // Never advance the live polling cursor while navigating history.
        detached=clipped || (data.size()>=requested && (latest.isEmpty() || earlier(end,latest)));
        if(batch.isEmpty()) {
            detached=false;
            following=bar()->maximum()-bar()->value()<=12;
            if(following) {jump->hide();markRead();}
            return;
        }
        auto next=rows+batch;
        if(next.size()>limit) {next.remove(0,next.size()-limit);older=true;}
        following=false;
        render(std::move(next),true);
        showJump();
    });
}

QStringList Chat::visibleIds() const {
    QStringList ids;
    if(!thread->viewport()->isVisible() || window()->isMinimized() || loading || restoring ||
       sending || !activity.poll.can_revise()) return ids;
    int top=bar()->value(),bottom=top+thread->viewport()->height();
    for(int i=qMax(0,firstPaint);i<=lastPaint && i<rows.size();++i) {
        const auto mid=id(rows.at(i));
        auto w=rendered.value(mid);
        if(!w) continue;
        if(w->y()>=bottom) break;
        if(w->isVisible() && w->y()+w->height()>top) ids<<mid;
    }
    return ids.mid(qMax(0,ids.size()-100));
}
static QString nextDecimal(QString id) {
    for(int i=id.size()-1;i>=0;--i) {
        if(id[i]!='9') {id[i]=QChar(id.at(i).unicode()+1);return id;}
        id[i]='0';
    }
    return "1"+id;
}
void Chat::revise() {
    if(revising || channel.isEmpty() || session->delay() || !revisions.isActive()) return;
    const auto ids=visibleIds();
    if(ids.isEmpty()) return;
    revising=true;
    const auto version=historyVersion;
    auto valid=[=](const Obj &m){return validId(id(m)) && m["channel_id"].toString()==channel &&
        m["content"].isString() && !earlier(ids.last(),id(m));};
    auto finish=[=](QHash<QString,Obj> changes,QSet<QString> missing) {
        revising=false;
        if(version!=historyVersion)return;
        QHash<QString,Obj> updates;
        QSet<QString> deleted;
        for(auto mid:visibleIds()) if(ids.contains(mid)) {
            if(changes.contains(mid)) updates.insert(mid,changes[mid]);
            if(missing.contains(mid)) deleted.insert(mid);
        }
        if(!updates.isEmpty() || !deleted.isEmpty()) applyRevisions(updates,deleted);
    };
    auto confirm=[=](QString mid,QHash<QString,Obj> changes,QSet<QString> missing) {
        readHistory(route(channel)+"/"+mid,[=](Response r) mutable {
            auto m=r.data.toObject();
            if(r.kind=="missing") missing.insert(mid);
            else if(r.ok() && id(m)==mid && valid(m)) changes[mid]=m;
            finish(changes,missing);
        });
    };
    auto cursor=nextDecimal(ids.last());
    if(ids.size()==1 || cursor.size()>20) {confirm(ids.last(),{},{});return;}
    auto path=str(xc::page_route(channel.toStdString(),cursor.toStdString(),true,ids.size()));
    readHistory(path,[=](Response r){
        if(version!=historyVersion){revising=false;return;}
        auto page=r.data.toArray();
        if(!r.ok() || !r.data.isArray() || page.size()>ids.size()) {revising=false;return;}
        QString low;
        QHash<QString,Obj> changes;
        QSet<QString> missing;
        for(auto v:page) {
            auto m=v.toObject();
            if(!valid(m) || changes.contains(id(m))) {revising=false;return;}
            changes[id(m)]=m;
            if(low.isEmpty() || earlier(id(m),low)) low=id(m);
        }
        // Only a covered gap is evidence of deletion. Verify a single
        // ambiguous oldest ID, even if the whole page is empty.
        for(auto mid:ids) if(!low.isEmpty() && !earlier(mid,low) && !changes.contains(mid)) missing.insert(mid);
        if(page.size()<ids.size() && (low.isEmpty() || earlier(ids.first(),low)) && visibleIds().contains(ids.first()))
            confirm(ids.first(),changes,missing);
        else finish(changes,missing);
    });
}
void Chat::messageRevision(const QString &cid,const Obj &update,const QSet<QString> &removed) {
    // A reference can outlive its original in the viewport or a cached page.
    const auto mid=id(update);
    auto affected=[&](const QString &key){return !key.isEmpty() && (key==mid || removed.contains(key));};
    auto quotesAffected=[&](const Rows &page){
        return std::any_of(page.cbegin(),page.cend(),[&](const Obj &row){
            return affected(id(row.value("referenced_message").toObject()));
        });
    };
    discardPage(cid);
    for(const auto &other:pages.keys())
        if(quotesAffected(pages.value(other).rows))discardPage(other);
    auto draft=drafts.find(cid);
    if(draft!=drafts.end() && removed.contains(id(draft->reply)))draft->reply={};
    if(channel!=cid && !quotesAffected(rows))return;
    ++historyVersion;
    for(auto dialog:findChildren<QDialog*>()){
        if(dialog->property("historyChannel").toString()!=cid)continue;
        const auto editing=dialog->property("historyMessage").toString();
        if(removed.contains(editing))dialog->reject();
        if(auto pins=dialog->findChild<QListWidget*>("pins")){
            for(int i=pins->count()-1;i>=0;--i){
                auto item=pins->item(i);
                const auto key=item->data(Qt::UserRole).toString();
                if(removed.contains(key))delete pins->takeItem(i);
                else if(key==mid && update.contains("content"))item->setText("Message edited · Open to view");
            }
        }
    }
    QHash<QString,Obj> updates;
    if(!mid.isEmpty())updates.insert(mid,update);
    applyRevisions(updates,removed);
}
static QJsonValue stableMedia(QJsonValue value) {
    if(value.isArray()) {
        Array a;
        for(auto v:value.toArray()) a.append(stableMedia(v));
        return a;
    }
    if(!value.isObject()) return value;
    auto o=value.toObject();
    for(auto k:o.keys()) {
        auto s=o[k].toString();
        if((k=="url" || k=="proxy_url") && (s.startsWith("https://cdn.discordapp.com/") ||
           s.startsWith("https://media.discordapp.net/"))) o[k]=s.section('?',0,0);
        else if(o[k].isArray() || o[k].isObject()) o[k]=stableMedia(o[k]);
    }
    return o;
}
bool sameAttachments(const QJsonValue &a,const QJsonValue &b) {
    return a==b || stableMedia(a)==stableMedia(b);
}
static bool reviseFields(Obj &old,const Obj &update) {
    // Rebind media actions when signed URLs change. Only the reveal state
    // uses stable identity. Gateway edits may contain just one field.
    bool changed=false;
    for(auto k:{"content","edited_timestamp","attachments","embeds","flags","pinned","mentions"}) {
        const auto value=update.value(k);
        if(value.isUndefined() || old.value(k)==value) continue;
        if(QString(k)=="flags" && ((old.value(k).toInt()^value.toInt())&4)==0) continue;
        old[k]=value;
        changed=true;
    }
    return changed;
}
void Chat::applyRevisions(QHash<QString,Obj> updates,QSet<QString> deleted) {
    if(updates.isEmpty() && deleted.isEmpty()) return;
    // Keep Qt's shared page until a real change. Reading an absent reference
    // through non-const operator[] would insert a null and invalidate the row.
    Rows next=rows;
    for(int i=rows.size()-1;i>=0;--i) {
        const auto &row=rows.at(i);
        const auto mid=id(row);
        if(deleted.contains(mid)) {next.removeAt(i);continue;}
        auto m=row;
        const auto update=updates.constFind(mid);
        bool changed=update!=updates.cend() && reviseFields(m,update.value());
        auto ref=row.value("referenced_message").toObject();
        if(!ref.isEmpty()) {
            const auto parent=id(ref);
            if(deleted.contains(parent)) {m.remove("referenced_message");changed=true;}
            else {
                const auto edit=updates.constFind(parent);
                if(edit!=updates.cend() && reviseFields(ref,edit.value())) {
                    m["referenced_message"]=ref;
                    changed=true;
                }
            }
        }
        if(changed) next[i]=std::move(m);
    }
    if(deleted.contains(id(reply))) {reply={};updateContext();}
    if(next.constData()==rows.constData()) return;
    render(next,!following);
    if(rows.isEmpty() && !detached)status();
    channelWelcome();
}
