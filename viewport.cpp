// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
int Chat::rowLimit() const {
    return lowMemory?xc::page_size:(media->conserving?100:xc::max_rows);
}
void Chat::dropSpares() {
    for(auto w:spareWidgets) w->deleteLater();
    spareWidgets.clear();
}
void Chat::resetView() {
    ++serial;
    heights.clear();reveals.clear();shownFiles.clear();
    divider.clear();highlighted.clear();
    findPanel->hide();findText->clear();
    searchLines.clear();matches.clear();matchPosition=-1;
}
bool Chat::grouped(const Rows &list,int i) const {
    if(i<1 || i>=list.size()) return false;
    const auto &a=list[i-1],&b=list[i];
    if(id(b)==divider || b["referenced_message"].isObject() || b["message_reference"].isObject()) return false;
    const QString uid=id(b["author"].toObject());
    if(uid.isEmpty() || uid!=id(a["author"].toObject())) return false;
    auto start=QDateTime::fromString(a["timestamp"].toString(),Qt::ISODate);
    auto end=QDateTime::fromString(b["timestamp"].toString(),Qt::ISODate);
    return start.isValid() && end.isValid() && start.date()==end.date() && start<=end && start.secsTo(end)<=300;
}
int Chat::estimate(const Obj &m,bool compact) const {
    auto s=m["content"].toString();
    int lines=qMax(s.count('\n')+1,1+s.size()/qMax(25,(thread->viewport()->width()-100)/8));
    int size=(compactMode?(compact?20:46):(compact?23:66))+qMin(100,lines-1)*17;
    if(m["referenced_message"].isObject()) size+=38;
    if(!m["reactions"].toArray().isEmpty()) size+=30;
    if(!m["attachments"].toArray().isEmpty() || !m["embeds"].toArray().isEmpty()) size+=lowMemory?22:135;
    if(id(m)==divider) size+=26;
    if(m["pinned"].toBool()) size+=24;
    return size;
}
int Chat::positionOf(QString mid) const {
    int y=8;
    for(const auto &row:rows) {
        if(id(row)==mid) return y;
        y+=heights.value(id(row),compactMode?46:66)+rowGap();
    }
    return -1;
}
void Chat::queueViewport() {
    if(viewQueued || rows.isEmpty()) return;
    viewQueued=true;
    QTimer::singleShot(0,this,[this]{viewQueued=false;updateViewport();});
}
void Chat::updateViewport() {
    if(rows.isEmpty() || restoring || !thread->isVisible() || window()->isMinimized()) return;
    if(deferredTail) {
        materialize(rows,false);
        markRead();
        return;
    }
    const int top=bar()->value(),h=thread->viewport()->height();
    if(firstPaint>=0 && lastPaint>=firstPaint && lastPaint<rows.size()) {
        auto first=rendered.value(id(rows.at(firstPaint))),last=rendered.value(id(rows.at(lastPaint)));
        const int buffer=lowMemory?60:95;
        if(first && last && (firstPaint==0 || first->y()<=top-buffer) &&
           (lastPaint+1==rows.size() || last->y()+last->height()>=top+h+buffer)) return;
    }
    materialize(rows,true);
}
void Chat::render(Rows next,bool preserve) {
    if(!next.isEmpty() && emptyPanel)emptyPanel->hide();
    materialize(std::move(next),preserve);
    if(findPanel->isVisible()) findMessages(false);
}
// A row that ever owned interactive content keeps its original lifetime.
static bool reusable(const Obj &m) {
    auto text=m["content"].toString();
    return !m["pinned"].toBool() && !text.isEmpty() && !text.contains("||") && !text.contains('<') &&
           validId(id(m["author"].toObject())) && !text.contains("https://") &&
           m["attachments"].toArray().isEmpty() && m["embeds"].toArray().isEmpty() &&
           !m["referenced_message"].isObject() && m["reactions"].toArray().isEmpty() &&
           !m["edited_timestamp"].isString() && !m["edited_timestamp"].toBool();
}
static bool reusableWidget(MessageRow *w) {
    return w->plain && !w->property("rebuild").toBool() && !w->property("marked").toBool() &&
           !w->text->hasSelectedText() && !w->text->hasFocus() && !w->findChild<QMenu*>();
}
static void updateText(MessageRow *w,const Obj &m) {
    w->setProperty("messageId",id(m));
    w->text->resetSimple(m["content"].toString());
    const auto when=m["timestamp"].toString();
    w->time->setText(w->grouped?QDateTime::fromString(when,Qt::ISODate).toLocalTime().toString("HH:mm"):stamp(when));
}
void Chat::releaseRow(QWidget *widget) {
    auto w=static_cast<MessageRow*>(widget);
    if(media->playing && w->isAncestorOf(media->playing)) media->stop();
    w->hide();
    if(lowMemory || media->conserving || spareWidgets.size()>=18 || !reusableWidget(w)) {
        w->deleteLater();return;
    }
    w->setProperty("messageId",QVariant());
    w->text->resetSimple({});
    w->time->clear();w->time->setToolTip({});
    if(w->author) w->author->clear();
    if(w->portrait) {
        w->portrait->setProperty("photoUrl",QVariant());
        w->portrait->clear();
        if(auto d=w->portrait->findChild<QLabel*>("presence")) {
            d->hide();d->setProperty("uid",QVariant());d->setToolTip({});d->clear();
        }
    }
    spareWidgets.append(w);
}
MessageRow *Chat::reuseRow(const Obj &m,bool grouped) {
    for(int i=spareWidgets.size()-1;i>=0;--i) {
        if(spareWidgets.at(i)->grouped!=grouped) continue;
        auto w=spareWidgets.takeAt(i);
        const auto person=m["author"].toObject();
        updateText(w,m);
        if(grouped) {
            w->time->setToolTip(display(person).toHtmlEscaped());
        } else {
            w->author->setText(display(person));
            setAvatar(w->portrait,person);
        }
        return w;
    }
    return nullptr;
}
void Chat::materialize(Rows next,bool preserve,QString target,std::optional<int> targetOffset) {
    if(rows.constData()!=next.constData())searchLines.clear();
    // Keep measured heights for the scroll track, but only build widgets in
    // a buffered range. Preserve an on-screen message across layout changes.
    const int top=bar()->value(),h=qMax(160,thread->viewport()->height());
    const bool bottom=following && !detached && target.isEmpty();
    // While following the live tail the model can advance without creating
    // hidden labels, avatars or previews. Leave scrolled-back history alone.
    if(bottom && !preserve && !next.isEmpty() && findPanel->isHidden() &&
       (!thread->isVisible() || window()->isMinimized())) {
        if(!deferredTail) {
            deferredTail=true;
            ++serial;restoring=false;
            dropSpares();heights.clear();
            firstPaint=0;lastPaint=-1;
            while(messages->count()>1) delete messages->takeAt(1);
            for(auto w:rendered) {w->hide();w->deleteLater();}
            rendered.clear();
        }
        // Keep only deliberate spoiler reveals for unchanged, retained messages.
        if(!reveals.isEmpty() || !shownFiles.isEmpty()) {
            QHash<QString,Obj> before;
            for(const auto &row:std::as_const(rows)) before.insert(id(row),row);
            auto text=std::move(reveals);
            auto files=std::move(shownFiles);
            reveals.clear();shownFiles.clear();
            for(const auto &row:std::as_const(next)) {
                const auto mid=id(row);
                const auto old=before.value(mid);
                if(text.contains(mid) && old.value("content")==row.value("content")) reveals.insert(mid,text.value(mid));
                if(files.contains(mid) && sameAttachments(old.value("attachments"),row.value("attachments"))) shownFiles.insert(mid,files.value(mid));
            }
        }
        rows=std::move(next);
        return;
    }
    deferredTail=false;
    const bool same=rows.constData()==next.constData();
    QHash<QString,Obj> previous;
    QSet<QString> keep;
    if(!same) {
        keep.reserve(next.size());
        for(const auto &m:std::as_const(next)) keep.insert(id(m));
    }
    QString anchor;
    int offset=0;
    int a=same?qMax(0,firstPaint):0,b=same?qMin(rows.size(),lastPaint+1):rows.size();
    if(b>a) previous.reserve(b-a);
    for(int i=a;i<b;++i) {
        const auto &m=rows.at(i);
        QString mid=id(m);
        if(!same && !keep.contains(mid)) {
            heights.remove(mid);reveals.remove(mid);shownFiles.remove(mid);
            continue;
        }
        previous.insert(mid,m);
        auto w=rendered.value(mid);
        if(!w || !w->isVisible() || w->height()<=0) continue;
        if(!w->property("rebuild").toBool()) heights[mid]=w->height();
        if(preserve && anchor.isEmpty() && w->y()+w->height()>top && w->y()<top+h) {
            anchor=mid;offset=w->y()-top;
        }
    }
    if(!target.isEmpty()) {anchor=target;offset=targetOffset.value_or(h/3);}
    if(target.isEmpty() && preserve && !rows.isEmpty() && (same || keep.contains(id(rows.constFirst()))) && top<25) {
        anchor=id(rows.constFirst());offset=8-top;
    }
    QVector<int> ys;
    ys.reserve(next.size()+1);
    int y=8,position=top;
    for(int i=0;i<next.size();++i) {
        auto &m=next.at(i);
        QString mid=id(m);
        if(!same && previous.contains(mid) && previous[mid]!=m) {
            heights.remove(mid);
            if(previous[mid].value("content")!=m.value("content")) reveals.remove(mid);
            if(shownFiles.contains(mid) && !sameAttachments(previous[mid].value("attachments"),m.value("attachments"))) shownFiles.remove(mid);
        }
        auto it=heights.constFind(mid);
        int measured=it==heights.cend()?0:it.value();
        if(measured<=0) heights[mid]=measured=estimate(m,grouped(next,i));
        if(anchor==mid) position=y-offset;
        ys.append(y);
        y+=measured+rowGap();
    }
    ys.append(y);
    position=qBound(0,bottom?y:position,qMax(0,y-h));
    int above=lowMemory?235:qMax(270,h/2),below=above;
    // Spend more of the existing overscan budget in the direction of travel.
    if(same && target.isEmpty() && preserve && firstPaint>=0 && lastPaint<int(next.size()) && lastPaint>=firstPaint) {
        const int behind=lowMemory?85:125;
        const int ahead=above*2-behind;
        if(position-ys[firstPaint]<ys[lastPaint+1]-position-h) {above=ahead;below=behind;}
        else {above=behind;below=ahead;}
    }
    int begin=0,end=next.size()-1;
    while(begin<end && ys[begin+1]<position-above) ++begin;
    while(end>begin && ys[end]>position+h+below) --end;
    restoring=true;
    firstPaint=begin;lastPaint=end;
    while(messages->count()>1) delete messages->takeAt(1);
    messages->setContentsMargins(0,ys[begin],0,7+y-ys[end+1]);
    QHash<QString,QWidget*> widgets;
    QSet<QString> active;
    if(end>=begin){widgets.reserve(end-begin+1);active.reserve(end-begin+1);}
    for(int i=begin;i<=end;++i) active.insert(id(next.at(i)));
    if(lowMemory || media->conserving) dropSpares();
    // When scrolling, reuse matching rows in this pass without hiding,
    // clearing and repolishing them. This costs no extra low-memory cache.
    QMultiHash<QString,QString> immediate;
    for(auto it=rendered.begin();it!=rendered.end();) {
        if(active.contains(it.key())) {++it;continue;}
        if(same && reusableWidget(static_cast<MessageRow*>(it.value()))) {
            immediate.insert(id(previous.value(it.key()).value("author").toObject()),it.key());
            ++it;continue;
        }
        releaseRow(it.value());
        it=rendered.erase(it);
    }
    for(int i=begin;i<=end;++i) {
        const Obj &m=next.at(i);
        auto mid=id(m);
        const bool unread=mid==divider;
        auto w=rendered.value(mid);
        // Scrolling through the same page cannot change who wrote the
        // preceding message. Avoid parsing timestamps for rows still on screen.
        const bool unchanged=w && same && w->property("unread").toBool()==unread;
        const bool compact=unchanged?static_cast<MessageRow*>(w)->grouped:grouped(next,i);
        if(w && !w->property("rebuild").toBool() && (unchanged ||
           (previous.value(mid)==m && w->property("compact").toBool()==compact && w->property("unread").toBool()==unread))) {
            rendered.remove(mid);
        } else {
            const bool simple=!unread && mid!=highlighted && reusable(m);
            w=nullptr;
            if(simple && !immediate.isEmpty()) {
                const auto person=m["author"].toObject();
                const auto uid=id(person);
                for(auto it=immediate.find(uid);it!=immediate.end() && it.key()==uid;++it) {
                    auto row=static_cast<MessageRow*>(rendered.value(it.value()));
                    if(row->grouped!=compact || previous.value(it.value()).value("author")!=person) continue;
                    rendered.remove(it.value());
                    immediate.erase(it);
                    updateText(row,m);
                    w=row;
                    break;
                }
            }
            // Rebind an outgoing row of the same layout in place when the
            // next author is different. No hide/show cycle or new layout.
            if(simple && !w) for(auto it=immediate.begin();it!=immediate.end();++it) {
                auto row=static_cast<MessageRow*>(rendered.value(it.value()));
                if(row->grouped!=compact) continue;
                rendered.remove(it.value());
                immediate.erase(it);
                const auto person=m["author"].toObject();
                updateText(row,m);
                if(compact) row->time->setToolTip(display(person).toHtmlEscaped());
                else {row->author->setText(display(person));setAvatar(row->portrait,person);}
                w=row;break;
            }
            if(simple && !w) w=reuseRow(m,compact);
            if(!w) {
                w=message(m,compact,unread);
                static_cast<MessageRow*>(w)->plain=simple;
                w->setProperty("marked",mid==highlighted);
            }
        }
        messages->addWidget(w);
        w->show();
        widgets.insert(mid,w);
    }
    for(auto w:rendered) releaseRow(w);
    rows=std::move(next);rendered=std::move(widgets);
    int key=++serial;

    messages->activate();
    QTimer::singleShot(0,this,[=]{
        if(serial!=key) return;
        QCoreApplication::sendPostedEvents(content,QEvent::LayoutRequest);
        messages->activate();
        if(bottom) bar()->setValue(bar()->maximum());
        else if(auto row=rendered.value(anchor)) {
            // A previously clipped message can become much shorter in compact mode.
            int align=targetOffset?qMax(offset,qMin(0,12-row->height())):offset;
            bar()->setValue(row->y()-align);
        }
        else bar()->setValue(position);

        restoring=false;media->schedule();queueViewport();
    });
}
void Chat::highlight(QString mid) {
    auto old=highlighted;
    highlighted=mid;
    for(auto name:{old,mid}) if(auto w=rendered.value(name)) {
        w->setProperty("marked",name==mid);
        w->style()->unpolish(w);w->style()->polish(w);w->update();
    }
}
void Chat::goToLoaded(QString mid,bool flash) {
    if(!validId(mid) || positionOf(mid)<0) return;
    following=false;
    if(flash) highlight(mid);
    materialize(rows,true,mid);
    jump->setText("Jump to latest ↓");jump->show();
    if(!findPanel->isVisible()) QTimer::singleShot(1800,this,[this,mid]{
        if(highlighted==mid && !findPanel->isVisible()) highlight({});
    });
}
void Chat::jumpTo(QString mid) {
    if(sending || loading || activity.poll.denied || !validId(mid) || channel.isEmpty()) return;
    if(positionOf(mid)>=0) {goToLoaded(mid);return;}
    loading=true;
    status("Locating original message…");
    readHistory(route(channel)+"?limit=50&around="+mid,[=](Response r){
        loading=false;
        auto batch=ordered(r.data.toArray(),channel);
        if(!r.ok() || !std::any_of(batch.begin(),batch.end(),[&](const Obj &m){return id(m)==mid;})) {
            status(r.ok()?"The original message is unavailable.":r.error);return;
        }
        status();
        following=false;detached=true;older=true;
        jump->setText("Jump to latest ↓");jump->show();
        highlight(mid);
        materialize(batch,false,mid);
        QTimer::singleShot(1800,this,[this,mid]{
            if(highlighted==mid && !findPanel->isVisible()) highlight({});
        });
        if(findPanel->isVisible()) findMessages(false);
    });
}
