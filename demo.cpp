// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
static Obj localise(Obj m) {
    m["timestamp"]=QDateTime::currentDateTimeUtc().addSecs(-m.take("age").toInt()).toString(Qt::ISODate);
    if(m.contains("referenced_message")) m["referenced_message"]=localise(m["referenced_message"].toObject());
    auto a=m["attachments"].toArray();
    for(int i=0;i<a.size();++i) {
        auto f=a.at(i).toObject();
        f["demo_path"]=rootPath()+"/assets/"+QFileInfo(f.take("artwork").toString()).fileName();
        a[i]=f;
    }
    if(!a.isEmpty()) m["attachments"]=a;
    return m;
}
Demo::Demo() {
    QFile file(rootPath()+"/demo.json");
    if(!file.open(QIODevice::ReadOnly)) return;
    db=QJsonDocument::fromJson(file.readAll()).object();
    me=db["me"].toObject();
    statuses=db["statuses"].toObject();
    initial=db["initial"].toString();
    Obj chats=db.take("history").toObject();
    for(auto cid:chats.keys()) {
        for(auto data:chats[cid].toArray()) {
            auto m=localise(data.toObject());
            m["channel_id"]=cid;
            history[cid].append(m);
        }
    }
}
Obj Demo::message(Obj author,QString cid,QString text) {
    return {{"author",author},{"content",text},{"channel_id",cid},{"id",QString::number(++serial)},
            {"timestamp",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
}
Obj Demo::simulate(QString current) {
    auto dm=db["dms"].toArray().at(current=="20"?1:0).toObject();
    Obj m=message(dm["recipients"].toArray().first().toObject(),id(dm),"Hey! Are you coming to the repair café?");
    history[id(dm)].append(m);
    return m;
}
// Only bundled demo artwork has a path. Chat attachments use a session key,
// so even offline media previews cannot follow a replaced directory entry.
Upload Demo::localFile(const QString &key) const {
    if(QDir::isAbsolutePath(key)) return Attachment::open(key);
    for(const auto &file:recentUploads)
        if(key=="upload-"+QString::number(file->selection)) return file;
    return {};
}
Response Demo::request(QString path,QByteArray method,Obj body,Uploads files) {
    if(path=="/users/@me") return {me};
    if(path.startsWith("/users/@me/guilds")) return {db["guilds"]};
    if(path=="/users/@me/channels" && method=="POST") {
        for(const auto &entry:directChannels()) {
            const auto recipients=entry.toObject().value("recipients").toArray();
            if(recipients.size()==1 && id(recipients.first().toObject())==body.value("recipient_id").toString())
                return {entry};
        }
        return {{},"Offline preview supports user IDs 2 through 6.","access"};
    }
    QStringList parts=path.section('?',0,0).split('/',Qt::SkipEmptyParts);
    auto cid=parts.value(1);
    if(parts.first()=="guilds") return {db["channels"].toObject()[cid]};
    auto &items=history[cid];
    if(parts.value(3)=="pins") {
        if(method=="GET") {
            Array list;
            auto before=QUrlQuery(path.section('?',1)).queryItemValue("before",QUrl::FullyDecoded);
            for(const auto &m:items) if(m["pinned"].toBool() && (before.isEmpty() || m["pin_time"].toString()<before))
                list.prepend(Obj{{"message",m},{"pinned_at",m["pin_time"]}});
            return {Obj{{"items",list},{"has_more",false}}};
        }
        for(auto &m:items) if(id(m)==parts.value(4)) {
            m["pinned"]=method=="PUT";
            m["pin_time"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
            return {};
        }
        return {{},"Message unavailable."};
    }
    if(method=="GET" && parts.size()==3) {
        QUrlQuery p(path.section('?',1));
        auto after=p.queryItemValue("after"), before=p.queryItemValue("before");
        int limit=p.queryItemValue("limit").toInt();
        Array result;
        auto around=p.queryItemValue("around");
        if(!around.isEmpty()) {
            for(int i=0;i<items.size();++i) if(id(items[i])==around) {
                for(auto &item:items.mid(qMax(0,i-limit/2),limit)) result.prepend(item);
                break;
            }
            return {result};
        }
        for(auto &m:items) {
            if(!after.isEmpty() && !earlier(after,id(m))) continue;
            if(!before.isEmpty() && !earlier(id(m),before)) continue;
            result.prepend(m);
            if(!after.isEmpty() && result.size()>=limit) break;
            if(result.size()>limit) result.removeLast();
        }
        return {result};
    }
    if(method=="POST") {
        auto m=message(me,cid,body["content"].toString());
        auto ref=body["message_reference"].toObject()["message_id"].toString();
        for(auto &other:items) if(id(other)==ref) m["referenced_message"]=other;
        Array attachments;
        for(const auto &file:std::as_const(files)) {
            const auto key="upload-"+QString::number(file->selection);
            attachments.append(Obj{{"filename",file->name},{"demo_path",key}});
            recentUploads.append(file);
            qint64 bytes=0;
            for(const auto &entry:std::as_const(recentUploads)) bytes+=entry->size;
            while(recentUploads.size()>32 || bytes>Attachment::limit) {
                bytes-=recentUploads.first()->size;
                recentUploads.removeFirst();
            }
        }
        if(!attachments.isEmpty()) m["attachments"]=attachments;
        Array users;
        for(auto uid:body["allowed_mentions"].toObject()["users"].toArray())
            for(const auto &row:items) if(id(row["author"].toObject())==uid.toString()) {users.append(row["author"]);break;}
        if(!users.isEmpty()) m["mentions"]=users;
        items.append(m);
        if(items.size()>500) items.removeFirst();
        return {m};
    }
    for(int i=0;i<items.size();++i) {
        auto &m=items[i];
        if(id(m)!=parts.value(3)) continue;
        if(parts.size()==7) {
            QString code=QUrl::fromPercentEncoding(parts[5].toUtf8());
            Obj emoji{{"name",code.section(':',0,0)},{"id",code.section(':',1)}};
            m["reactions"]=changedReaction(m["reactions"].toArray(),emoji,method=="PUT",true);
        } else if(method=="DELETE") { items.removeAt(i); return {}; }
        else if(method=="PATCH") {
            m["content"]=body["content"];
            m["edited_timestamp"]=true;
        }
        return {m};
    }
    return {{},"This message no longer exists.","missing"};
}
