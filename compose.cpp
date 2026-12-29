// SPDX-License-Identifier: GPL-3.0-only
#include "chat.hpp"
#include <algorithm>
#include <QtCore/qcryptographichash.h>

void Chat::chooseFiles(QStringList paths,Paste paste) {
    if(sending || paths.isEmpty()) return;
    auto next=files;
    qint64 total=0;
    for(const auto &file:std::as_const(next)) total+=file->size;
    for(const auto &path:paths) {
        const auto absolute=QFileInfo(path).absoluteFilePath();
        if(std::any_of(next.cbegin(),next.cend(),[&](const Upload &f){return f->path==absolute;})) continue;
        if(next.size()>=10) {status("Attach up to ten files per message.");return;}
        auto file=Attachment::open(absolute,paste.get());
        if(!file) {status("Choose readable regular files. Symbolic links are not supported.");return;}
        if(file->size>Attachment::limit-total) {status("Attachments are limited to 10 MiB combined.");return;}
        total+=file->size;
        next.append(std::move(file));
    }
    files=std::move(next);
    if(paste) pastes.append(std::move(paste));
    updateContext();editor->setFocus();status();
}
void Chat::attachmentMenu() {
    if(sending || files.isEmpty()) return;
    auto menu=new QMenu(attachmentsButton);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for(const auto &file:files) {
        auto title=QString(file->name).replace("&","&&");
        menu->addAction("Remove  ·  "+title,this,[this,file,cid=channel]{
            if(cid!=channel || sending) return;
            files.removeAll(file);
            for(int i=pastes.size()-1;i>=0;--i) if(pastes[i]->fileName()==file->path) pastes.removeAt(i);
            updateContext();
        });
    }
    menu->popup(attachmentsButton->mapToGlobal(QPoint()));
}
void Chat::updateContext() {
    updateRetry();
    QStringList hints;
    const auto first=files.isEmpty() || lowMemory?Upload{}:files.first();
    const auto selection=first?first->selection:0;
    if(thumbnailSelection!=selection) {
        thumbnailSelection=selection;
        int ticket=++thumbnailTicket;
        attachmentThumbnail->clear();attachmentThumbnail->hide();
        if(first && !media->underPressure() && first->size<=qint64(xc::preview_limit))
            asyncFrame({},first,first->name.endsWith(".gif",Qt::CaseInsensitive),{68,48},[self=QPointer<Chat>(this),ticket](Frame frame){
                if(!self || self->thumbnailTicket!=ticket || frame.image.isNull() || self->media->underPressure()) return;
                self->attachmentThumbnail->setPixmap(QPixmap::fromImage(frame.image).scaled(68,48,Qt::KeepAspectRatio,Qt::SmoothTransformation));
                self->attachmentThumbnail->show();
            });
    }
    if(!reply.isEmpty()) hints<<"Replying to "+display(reply["author"].toObject()).left(38);
    if(!files.isEmpty()) {
        auto name=files.first()->name;
        if(files.size()>1) name+=QString("  +%1").arg(files.size()-1);
        hints<<name;
    }
    attachmentsButton->setVisible(!files.isEmpty() && !sending);
    context->setVisible(!hints.isEmpty());
    if(!sending) hints<<"Esc to cancel";
    context->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    context->setToolTip(hints.join("\n").toHtmlEscaped());
    context->setText(fontMetrics().elidedText(hints.join("  ·  "),Qt::ElideMiddle,qMax(135,thread->width()-(sending?435:230))));
}
void Chat::cancel() {
    reply={};files.clear();pastes.clear();updateContext();
}
void Chat::showTransfer() {
    const auto job=jobs.value(channel);
    bool uploading=job && !files.isEmpty() && job->percent>=0;
    progress->setVisible(uploading);cancelUpload->setVisible(uploading);
    attachmentsButton->setVisible(!files.isEmpty() && !sending);
    if(uploading) {
        progress->setValue(job->percent);
        progress->setFormat(job->percent==100?"Finishing…":"%p%");
    }
}
// Keep a digest and a short-lived request ID, never a second copy of a draft
// or a queued upload. A changed reply or attachment is a different message.
static QByteArray fingerprint(Obj body,const Uploads &files) {
    Array selections;
    for(const auto &file:files) selections.append(QString::number(file->selection));
    body["localFiles"]=selections;
    return QCryptographicHash::hash(QJsonDocument(body).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256);
}
void Chat::updateRetry() {
    auto it=retries.constFind(channel);
    retrySend->setVisible(!session->authPaused() && !sending && !channel.isEmpty() && editor->isEnabled() &&
                          it!=retries.cend() && it->fingerprint==fingerprint(outgoing(),files));
}
void Chat::reconcileSend(const Rows &batch) {
    auto it=retries.constFind(channel);
    if(it==retries.cend()) return;
    for(const auto &m:batch) {
        if(id(m["author"].toObject())!=id(me) || m["nonce"].toString()!=it->nonce) continue;
        const bool same=it->fingerprint==fingerprint(outgoing(),files);
        retries.remove(channel);failures.remove(channel);
        if(same) {selectedMentions.clear();editor->clear();cancel();}
        updateRetry();status("Delivery confirmed.");break;
    }
}
void Chat::send() {attemptSend(false);}
void Chat::attemptSend(bool retryOnly) {
    if(session->authPaused() || sending || channel.isEmpty() || !editor->isEnabled()) return;
    auto body=outgoing();
    const auto text=body["content"].toString();
    if(text.trimmed().isEmpty() && files.isEmpty()) return;
    if(text.toUcs4().size()>2000) {status("Message too long. Use at most 2,000 characters.");return;}
    const auto hash=fingerprint(body,files);
    const auto now=QDateTime::currentMSecsSinceEpoch();
    auto attempt=retries.value(channel);
    if(attempt.fingerprint!=hash) {
        if(retryOnly) {
            updateRetry();status("This draft has changed. Review it before sending.");return;
        }
        attempt={hash,QString::number(QRandomGenerator::system()->generate64()),now};
    } else if(now<attempt.createdAt || now-attempt.createdAt>90000) {
        // Beyond the short deduplication window never silently risk another send.
        const auto cid=channel;
        auto confirm=new QMessageBox(QMessageBox::Warning,"Check delivery",
            "The previous send may have succeeded. Check the chat first. Send this message again?",
            QMessageBox::Yes|QMessageBox::Cancel,this);
        confirm->setObjectName("confirmRetry");
        confirm->setDefaultButton(QMessageBox::Cancel);
        confirm->setAttribute(Qt::WA_DeleteOnClose);
        connect(confirm,&QMessageBox::finished,this,[=](int result){
            if(result!=QMessageBox::Yes || channel!=cid || sending || !editor->isEnabled() ||
               retries.value(cid).nonce!=attempt.nonce || fingerprint(outgoing(),files)!=hash) return;
            retries.remove(cid);send();
        });
        confirm->open();return;
    }
    if(session->delay()) {
        status("Rate limited. Try again in "+QString::number((session->delay()+999)/1000)+" s.");return;
    }
    body["nonce"]=attempt.nonce;
    body["enforce_nonce"]=true;
    change("POST",{},body,files,attempt);
}
void Chat::change(QByteArray method,QString mid,Obj body,Uploads attachment,SendAttempt attempt) {
    if(sending || channel.isEmpty() || activity.poll.denied) return;
    if(jobs.size()>=3) {status("Wait for one of your three pending requests to finish.");return;}
    if(session->containsSecret(body.value("content").toString())) {status("This message contains your session token. It was not sent.");return;}
    ++epoch;
    loading=restoring=revising=false;
    poll.stop();revisions.stop();activity.poll={};
    const auto cid=channel;
    if(method=="POST") {retries.remove(cid);failures.remove(cid);}
    auto job=std::make_shared<Transfer>();
    jobs.insert(cid,job);
    if(!attachment.isEmpty()) job->percent=0;
    job->label=attachment.isEmpty()?(method=="POST"?"Sending…":"Saving…"):(attachment.size()==1?QString("Uploading file…"):QString("Uploading %1 files…").arg(attachment.size()));
    job->progress=[this,cid]{if(cid==channel) showTransfer();};
    sending=true;enable(false);mentionList->hide();
    updateContext();showTransfer();status(job->label);
    session->call(route(cid)+(mid.isEmpty()?"":"/"+mid),[this,method,mid,cid,attempt](Response r){
        jobs.remove(cid);
        discardPage(cid);
        if(method=="POST") {
            const auto ack=r.data.toObject();
            if(r.ok() && (!validId(id(ack)) || ack["channel_id"].toString(cid)!=cid))
                r=Response({},"Delivery unconfirmed. Check the chat before retrying.","retry");
            if(r.kind=="retry" && !attempt.nonce.isEmpty()) {
                if(retries.size()>=128) retries.erase(retries.begin());
                retries.insert(cid,attempt);
                if(!session->delay()) networkOk=false;
                updateConnection();
            }
        }
        if(r.ok() && method=="POST") {
            networkOk=true;updateConnection();
            drafts.remove(cid);
            if(cid==channel) {selectedMentions.clear();editor->clear();cancel();}
        }
        if(channel!=cid) {
            if(!r.ok()) {
                failures[cid]=r.error;
                status("A change in another conversation failed. Return there to retry.");
            }
            return;
        }
        sending=false;showTransfer();
        if(activity.poll.denied){returnPending=false;return;}
        enable(true);updateContext();
        if(returnPending) {
            returnPending=false;
            if(!r.ok()) failures[cid]=r.error;
            refresh();
            return;
        }
        status(r.error);
        if(r.ok()) {
            auto message=r.data.toObject();
            if(method=="DELETE") applyRevisions({},{mid});
            else if(method=="PATCH" && id(message)==mid) applyRevisions({{mid,message}},{});
            else if(method=="POST" && validId(id(message)) && message["channel_id"].toString(cid)==cid) {
                message["channel_id"]=cid;
                // Keep the previous poll cursor. Other messages may have
                // arrived before the POST completed, even on a slow upload.
                auto cursor=latest;
                if(positionOf(id(message))<0) addMessages({message});
                latest=cursor;
            } else {refresh();return;}
        }
        schedule();
        // Catch up if a live dispatch arrived while this editor was busy.
        if(session->sharedGateway() && live)nudge();
        editor->setFocus();
    },method,body,attachment,job);
}
void Chat::updateMentions() {
    mentionList->hide();mentionOffset=-1;
    if(channel.isEmpty() || sending || !editor->isEnabled() || editor->textCursor().hasSelection()) return;
    const int pos=editor->textCursor().position();
    auto text=editor->toPlainText().left(pos);
    if(text.lastIndexOf('@')<qMax(0,pos-33)) return;
    static const QRegularExpression re(R"((?:^|\s)@([^\s@<>]{0,32})$)");
    auto match=re.match(text);
    if(!match.hasMatch()) return;
    auto query=match.captured(1);
    mentionOffset=pos-query.size()-1;
    mentionList->clear();
    QSet<QString> seen;
    auto add=[&](const Obj &person) {
        auto uid=id(person);
        auto user=person["username"].toString();
        auto name=display(person);
        static const QRegularExpression valid("^[a-zA-Z0-9_.]{1,32}$");
        if(!validId(uid) || seen.contains(uid) || !valid.match(user).hasMatch() || mentionList->count()>=8 ||
            (!user.startsWith(query,Qt::CaseInsensitive) && !name.contains(query,Qt::CaseInsensitive))) return;
        seen.insert(uid);
        auto item=new QListWidgetItem(name+"     @"+user,mentionList);
        item->setData(Qt::UserRole,user);item->setData(Qt::UserRole+1,uid);
        item->setSizeHint({0,25});
    };
    if(channels->currentItem()) for(auto v:channels->currentItem()->data(Qt::UserRole).toJsonObject()["recipients"].toArray()) add(v.toObject());
    for(int i=rows.size()-1;i>=0 && mentionList->count()<8;--i) {
        const auto &m=rows.at(i);
        add(m["author"].toObject());
        for(auto v:m["mentions"].toArray()) add(v.toObject());
    }
    if(mentionList->count()) {
        mentionList->setCurrentRow(0);
        mentionList->setFixedHeight(25*qMin(4,mentionList->count())+4);
        mentionList->show();
    }
}
void Chat::insertMention() {
    auto item=mentionList->currentItem();
    if(!item || mentionOffset<0) return;
    auto user=item->data(Qt::UserRole).toString();
    selectedMentions.insert(user,item->data(Qt::UserRole+1).toString());
    auto cursor=editor->textCursor();
    cursor.setPosition(mentionOffset,QTextCursor::KeepAnchor);
    cursor.insertText("@"+user+" ");
    editor->setTextCursor(cursor);mentionList->hide();editor->setFocus();
}
Obj Chat::outgoing() const {
    const auto raw=editor->toPlainText();
    static const QRegularExpression re(R"re((?:^|\s)@([a-zA-Z0-9_.]{1,32})(?![a-zA-Z0-9_]))re");
    QString text;
    int start=0;
    Array users;
    auto it=re.globalMatch(raw);
    while(it.hasNext()) {
        auto m=it.next();
        auto key=m.captured(1);
        if(key.endsWith('.') && !selectedMentions.contains(key)) key.chop(1);
        auto uid=selectedMentions.value(key);
        if(!validId(uid)) continue;
        int offset=m.capturedStart(1)-1;
        text+=raw.mid(start,offset-start)+"<@"+uid+">";
        start=offset+1+key.size();
        if(!users.contains(uid) && users.size()<100) users.append(uid);
    }
    auto body=payload(text+raw.mid(start),id(reply));
    if(!users.isEmpty()) body["allowed_mentions"]=Obj{{"users",users},{"parse",Array{}},{"replied_user",false}};
    return body;
}
