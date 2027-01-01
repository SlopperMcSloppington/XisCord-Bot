// SPDX-License-Identifier: GPL-3.0-only
#include "client.hpp"
#include "version.hpp"
#include "diagnostics.hpp"
#include <algorithm>
#include <openssl/evp.h>

Upload Attachment::open(const QString &path,const QTemporaryFile *paste,qint64 maxSize,QString *error) {
    if(error) *error="Choose a readable regular file without symbolic links in its path.";
    if(path.isEmpty() || !QDir::isAbsolutePath(path) || path.contains(QChar(0))) return {};
    const auto encoded=QFile::encodeName(path);
    if(QFile::decodeName(encoded)!=path) return {};
    if(paste && (!paste->isOpen() || paste->handle()<0 || paste->fileName()!=path)) return {};
    auto file=std::shared_ptr<Attachment>(new Attachment);
    using Digest=std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)>;
    Digest hash(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    if(!hash || EVP_DigestInit_ex(hash.get(),EVP_sha256(),nullptr)!=1)return {};
    const auto result=file->snapshot.capture(encoded.toStdString(),maxSize,paste?paste->handle():-1,
        [&](const char *bytes,std::size_t size){return EVP_DigestUpdate(hash.get(),bytes,size)==1;});
    using Result=xc::FileSnapshot::Result;
    if(result!=Result::Ok) {
        if(error && result==Result::TooLarge) *error="Attachments are limited to 10 MiB combined.";
        if(error && result==Result::Full) *error="Send or remove other attachments first. Up to 40 MiB can be pending.";
        return {};
    }
    file->path=path;
    file->name=QFileInfo(path).fileName();
    file->size=file->snapshot.size();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length=0;
    if(!file->unchanged() || EVP_DigestFinal_ex(hash.get(),digest,&length)!=1 || length!=32)return {};
    file->digest=QByteArray(reinterpret_cast<const char *>(digest),int(length));
    file->selection=QRandomGenerator::global()->generate64();
    if(error) error->clear();
    return file;
}
bool Attachment::unchanged() const {
    return snapshot.sealed() && size==snapshot.size();
}
qint64 UploadDevice::readData(char *data,qint64 length) {
    return file->snapshot.read(data,length,pos());
}

QString emojiCode(const Obj &e) {
    const auto s=e[QStringLiteral("name")].toString();
    if(s.isEmpty() || s.size()>80) return {};
    const auto uid=id(e);
    if(!uid.isEmpty()) {
        static const QRegularExpression name(R"(\A[A-Za-z0-9_]{1,32}\z)");
        if(!validId(uid) || !name.match(s).hasMatch()) return {};
        return s+":"+uid;
    }
    bool unicode=false;
    for(auto ch:s.toUcs4()) {
        if(ch>=128) unicode=true;
        else if(!(ch>='0' && ch<='9') && ch!='*' && ch!='#') return {};
    }
    return unicode?s:QString();
}
Array changedReaction(Array rows,Obj e,bool add,bool mine) {
    auto code=emojiCode(e);
    if(code.isEmpty()) return rows;
    for(int i=0;i<rows.size();++i) {
        auto r=rows.at(i).toObject();
        if(emojiCode(r["emoji"].toObject())!=code) continue;
        if(mine && r["me"].toBool()==add) return rows;
        int count=qBound(0,r["count"].toInt(),1000000000)+(add?1:-1);
        if(mine) r["me"]=add;
        r["count"]=count;
        if(count<=0) rows.removeAt(i);
        else rows[i]=r;
        return rows;
    }
    if(add) rows.append(Obj{{"emoji",e},{"count",1},{"me",mine}});
    return rows;
}
Rows ordered(Array input,QString channel,QString after) {
    if(input.isEmpty())return {};
    Rows result;
    result.reserve(qMin(input.size(),xc::page_size));
    bool ascending=true,descending=true;
    QString last;
    for(const auto &v:std::as_const(input)){
        const auto m=v.toObject();
        auto mid=id(m);
        if(!validId(mid) || (m.contains(QStringLiteral("channel_id")) && m[QStringLiteral("channel_id")].toString()!=channel) ||
           (!after.isEmpty() && !earlier(after,mid))) continue;
        if(!last.isEmpty()){
            ascending=ascending && earlier(last,mid);
            descending=descending && earlier(mid,last);
        }
        last=std::move(mid);
        result.append(m);
    }
    // Normal API pages already have a strict order. Keep the last copy of
    // repeated IDs and sort only when the page arrives out of order.
    if(ascending)return result;
    if(descending){std::reverse(result.begin(),result.end());return result;}
    QHash<QString,Obj> byId;
    byId.reserve(result.size());
    for(const auto &m:std::as_const(result))byId.insert(id(m),m);
    result.clear();
    for(const auto &m:std::as_const(byId))result.append(m);
    std::sort(result.begin(),result.end(),[](const Obj &a,const Obj &b){return earlier(id(a),id(b));});
    return result;
}
Obj payload(QString text,QString reply,bool edit) {
    Obj mentions{{"parse",Array{}}};
    if(!edit) mentions["replied_user"]=false;
    Obj body{{"content",text},{"allowed_mentions",mentions}};
    if(validId(reply) && !edit) body["message_reference"]=Obj{{"message_id",reply}};
    return body;
}
bool previewUrl(const QString &value) {
    if(value.size()>8192) return false;
    QUrl u(value,QUrl::StrictMode);
    auto p=u.path();
    if(!u.isValid() || u.scheme()!="https" || !u.userInfo().isEmpty() || u.port(443)!=443 ||
       u.hasFragment() || p.contains('\\') || p.split('/').contains("..") || p.contains(QChar(0))) return false;
    static const QRegularExpression proxies(R"(^images-ext-[0-9]+\.discordapp\.net$)");
    static const QRegularExpression attachment(R"(^/(?:ephemeral-)?attachments/[0-9]+/[0-9]+/[^/]+$)");
    if(p.startsWith("/external/")) return u.host()=="media.discordapp.net" || proxies.match(u.host()).hasMatch();
    return (u.host()=="cdn.discordapp.com" || u.host()=="media.discordapp.net") && attachment.match(p).hasMatch();
}

static QNetworkRequest safeRequest(const QString &url) {
    QNetworkRequest req{QUrl(url,QUrl::StrictMode)};
    using R=QNetworkRequest;
    req.setAttribute(R::RedirectPolicyAttribute,R::ManualRedirectPolicy);
    req.setAttribute(R::AuthenticationReuseAttribute,R::Manual);
    req.setAttribute(R::CookieLoadControlAttribute,R::Manual);
    req.setAttribute(R::CookieSaveControlAttribute,R::Manual);
    req.setAttribute(R::CacheSaveControlAttribute,false);
    req.setRawHeader("User-Agent",QByteArray("DiscordBot (https://discord.com/developers/applications, ")+xiscordVersion+") XisCord-Bot (independent Linux client)");
    req.setTransferTimeout(20000);
    return req;
}
void Session::drain(QNetworkReply *r,int limit,std::function<void(int,bool,QByteArray)> done) {
    struct Body {QByteArray data;bool rejected=false;};
    auto body=std::make_shared<Body>();
    r->setReadBufferSize(65536);
    auto consume=[r,limit,body]{
        // Read straight into bounded storage. The response limit is not an
        // allocation hint, and Content-Length need not match decoded bytes.
        auto &bytes=body->data;
        while(!body->rejected && r->isOpen()) {
            const auto available=r->bytesAvailable();
            if(available<=0)break;
            const int used=bytes.size();
            if(available>limit-used){body->rejected=true;break;}
            const int chunk=qMin<int>(int(available),65536);
            if(bytes.capacity()<used+chunk)
                bytes.reserve(qMin(limit,qMax(used+chunk,bytes.capacity()*2)));
            bytes.resize(used+chunk);
            const auto received=r->read(bytes.data()+used,chunk);
            if(received!=chunk)bytes.resize(used+qMax(0,int(received)));
            if(received<=0){
                body->rejected=received<0 || r->isFinished();
                break;
            }
        }
        if(body->rejected && !r->isFinished())r->abort();
    };
    connect(r,&QNetworkReply::readyRead,this,consume);
    connect(r,&QNetworkReply::finished,this,[=]{
        consume();
        int status=r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool ok=!body->rejected && r->error()==QNetworkReply::NoError;
        r->deleteLater();
        done(status,ok,body->rejected?QByteArray():std::move(body->data));
    });
    QTimer::singleShot(40000,r,[r]{ if(!r->isFinished()) r->abort(); });
}
void Session::login(QByteArray value,Done done) {
    // Personal and bot tokens can look alike. Never try the other auth schemes.
    auto raw=value.trimmed();
    if(raw.startsWith("Bot "))raw.remove(0,4);
    static const QRegularExpression format(R"(\A[A-Za-z0-9._~+/=-]{1,2048}\z)");
    if(!token.isEmpty() || demo || value.contains('\r') || value.contains('\n') ||
       !format.match(QString::fromLatin1(raw.constData(),raw.size())).hasMatch()){
        diagnostics::event(diagnostics::Event::LoginInputRejected);
        done({{},"Enter one bot token, with or without the Bot prefix."});return;
    }
    token="Bot "+raw;
    call("/users/@me",[this,done](Response r){
        auto o=r.data.toObject();
        if(!r.ok() || !o.value("bot").toBool() || !validId(id(o)) || o["username"].toString().isEmpty()) {
            token.clear();
            if(r.ok())diagnostics::event(diagnostics::Event::GatewayAccountMismatch);
            done({{},r.ok()?"Only verified Discord bot accounts can sign in.":r.error,r.kind});
            return;
        }
        for(auto key:{"id","username","global_name","discriminator","avatar","bot"}) me[key]=o[key];
        // Fetch the bot-specific Gateway descriptor only after validating the account.
        call("/gateway/bot",[this,done](Response g){
            const auto info=g.data.toObject();
            const auto url=info.value("url").toString();
            auto failure=g.error;
            if(g.ok() && url!="wss://gateway.discord.gg" && url!="wss://gateway.discord.gg/")
                failure="Discord returned an unexpected bot Gateway address.";
            if(g.ok() && info.value("session_start_limit").toObject().value("remaining").toInt(-1)==0)
                failure="The bot has no Gateway starts remaining. Try again after Discord resets the limit.";
            if(!failure.isEmpty()){
                token.clear();me={};done({{},failure,g.kind});return;
            }
            gatewayUrl="wss://gateway.discord.gg/?v=10&encoding=json";
            done({me});
        });
    });
}
void Session::pauseLogin(bool loginChanged) {
    if(paused)return;
    changed=loginChanged;
    if(changed)rejected=true;
    paused=true;
    ++authGeneration;
    diagnostics::event(diagnostics::Event::ChatPaused);
    if(onAuthPaused)onAuthPaused();
}
// The Gateway must confirm the same bot as REST. No credential exchange.
bool Session::acceptVoiceReady(const Obj &data) {
    if(!nativeVoiceAvailable() || demo || gatewayUrl.isEmpty())return false;
    const auto account=data.value("user").toObject();
    if(!validId(id(me)) || id(account)!=id(me) || !account.value("bot").toBool()){
        diagnostics::event(diagnostics::Event::GatewayAccountMismatch);
        return false;
    }
    const auto sessionId=data.value("session_id").toString();
    if(sessionId.isEmpty() || sessionId.size()>2048 ||
       std::any_of(sessionId.cbegin(),sessionId.cend(),[](QChar c){return !c.isPrint() || c.isSpace();})){
        diagnostics::event(diagnostics::Event::GatewayInvalidReady);
        return false;
    }
    if(data.contains("auth_token")){
        diagnostics::event(diagnostics::Event::GatewayLoginChanged);
        return false;
    }
    return true;
}
// Only the explicit Check login action can probe an interrupted session.
// Never replay a send, a call or a failed channel operation here.
void Session::checkLogin(Done done) {
    if(!canCheckLogin()){done({{},"Login check unavailable.","access"});return;}
    checking=true;
    http()->clearAccessCache();
    call("/users/@me",[this,done](Response r){
        checking=false;
        const auto account=r.data.toObject();
        if(r.ok() && (id(account)!=id(me) || !account.value("bot").toBool() || account["username"].toString().isEmpty())){
            rejected=true;
            done({{},"Account could not be verified. Sign in again.","access"});
            return;
        }
        if(r.unauthorized()) rejected=true;
        if(r.ok()){paused=false;++authGeneration;}
        done(r);
    });
}
// Classify only allowlisted routes. Never retain the URL in the callback.
static diagnostics::Request requestType(const QString &path,bool checking){
    using R=diagnostics::Request;
    if(path=="/users/@me")return checking?R::CheckLogin:R::Login;
    if(path=="/gateway/bot")return R::Gateway;
    if(path.startsWith("/users/@me/guilds"))return R::Servers;
    if(path.startsWith("/guilds/") || path=="/users/@me/channels")return R::Channels;
    if(path.contains("/messages"))return R::Messages;
    return R::Api;
}
void Session::call(QString path,Done done,QByteArray method,Obj body,Uploads files,Job job) {
    auto fail=[=](QString msg){done({{},msg,"access"});};
    if(!xc::allowed_request(path.toStdString(),method.toStdString()) ||
       (!files.isEmpty() && (method!="POST" || files.size()>10))) return fail("Unsupported request.");
    if(path=="/users/@me/channels" && (body.size()!=1 || !files.isEmpty() ||
       !xc::dm_recipient(body.value("recipient_id").toString().toStdString(),id(me).toStdString())))
        return fail("Enter the Discord user ID of someone other than this bot.");
    const bool identity=path=="/users/@me";
    if(paused && !(identity&&checking)){
        done({{},changed?"Login changed. Session paused.":"Session paused (401).","unauthorized"});
        return;
    }
    qint64 total=0;
    for(const auto &file:std::as_const(files)) {
        if(!file || !file->unchanged()) return fail("Attachment changed. Remove it and choose the file again.");
        if(file->size>Attachment::limit-total) return fail("Attachments exceed 10 MiB combined.");
        total+=file->size;
    }
    if(demo) {
        QTimer::singleShot(0,this,[=]{
            if(job && job->cancelled) {done({{},"Upload cancelled.","cancelled"});return;}
            done(demo->request(path,method,body,files));
        });
        return;
    }
    if(!token.startsWith("Bot ") || token.size()<=4 || (!identity && verifiedBot().isEmpty())) return fail("Sign in as a bot.");
    if(delay()) {done({{},"Rate limited. Please wait.","retry"});return;}
    if(containsSecret(body.value("content").toString())) return fail("This message contains your session token. It was not sent.");
    auto transport=http();
    auto req=safeRequest(QStringLiteral("https://discord.com/api/v10")+path);
    req.setRawHeader("Authorization",token);
    auto data=QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply;
    if(!files.isEmpty()) {
        auto form=std::make_unique<QHttpMultiPart>(QHttpMultiPart::FormDataType);
        QHttpPart text;
        text.setRawHeader("Content-Disposition","form-data; name=\"payload_json\"");
        text.setRawHeader("Content-Type","application/json");
        text.setBody(data);
        form->append(text);
        for(int i=0;i<files.size();++i) {
            const auto &file=files.at(i);
            auto name=file->name;
            name.replace(QRegularExpression("[^a-zA-Z0-9 ._()-]"),"_");
            QHttpPart part;
            part.setRawHeader("Content-Disposition","form-data; name=\"files["+QByteArray::number(i)+"]\"; filename=\""+name.toUtf8()+"\"");
            part.setRawHeader("Content-Type","application/octet-stream");
            part.setBodyDevice(new UploadDevice(file,form.get()));
            form->append(part);
        }
        reply=transport->post(req,form.get());
        form.release()->setParent(reply);
        if(job) connect(reply,&QNetworkReply::uploadProgress,this,[job](qint64 sent,qint64 size){
            if(size<=0 || job->cancelled) return;
            job->percent=int(qBound<qint64>(0,100*sent/size,100));
            if(job->progress) job->progress();
        });
    } else if(method=="GET") reply=transport->get(req);
    else if(method=="DELETE") reply=transport->deleteResource(req);
    else {
        if(!body.isEmpty()) req.setRawHeader("Content-Type","application/json");
        reply=transport->sendCustomRequest(req,method,body.isEmpty()?QByteArray():data);
    }
    if(job) job->reply=reply;
    const auto started=clock.elapsed();
    const auto generation=authGeneration;
    const auto operation=diagnostics::active()?requestType(path,checking):diagnostics::Request::Api;
    drain(reply,8*1024*1024,[this,done,job,started,method,identity,generation,operation](int status,bool ok,QByteArray bytes){
        if(job && job->cancelled) {done({{},"Upload cancelled. Check the chat before retrying.","cancelled"});return;}
        if(method=="GET" && ok) latencyMs=int(clock.elapsed()-started);
        auto doc=QJsonDocument::fromJson(bytes);
        Obj o=doc.object();
        if(diagnostics::active())
            diagnostics::response(operation,status,o.value("code").toInt(-1),clock.elapsed()-started);
        auto result=xc::response(status,ok,!me.isEmpty(),!doc.isNull(),o["retry_after"].toDouble(),o["code"].toInt()==10008);
        if(status==403 && o["code"].toInt()==50007)
            result.message="Discord won’t let this bot message that user. They may have DMs disabled or no server in common with the bot.";
        if(result.wait) pause=qMax(pause,clock.elapsed()+result.wait*1000);
        if(status==401 && !identity && !paused && generation==authGeneration &&
           !verifiedBot().isEmpty()){
            pauseLogin(false);
        }
        done({doc.isArray()?QJsonValue(doc.array()):QJsonValue(o),str(result.message),result.category});
    });
}
QNetworkReply *Session::requestOriginal(const QString &url) {
    if(demo || !previewUrl(url)) return nullptr;
    return http()->get(safeRequest(url));
}
void Session::download(QString url,Download done,bool avatar) {
    static const QRegularExpression icon(R"(\Ahttps://cdn\.discordapp\.com/(?:(?:(?:avatars|icons)/[0-9]{1,20}|guilds/[0-9]{1,20}/users/[0-9]{1,20}/avatars)/[A-Za-z0-9_]{1,128}\.png\?size=128|embed/avatars/[0-5]\.png)\z)");
    if(demo || !(avatar?icon.match(url).hasMatch():previewUrl(url))) {done({});return;}
    // Never forward session headers, cookies or redirects to media hosts.
    drain(http()->get(safeRequest(url)),avatar?524288:xc::preview_limit,[done](int s,bool ok,QByteArray b){
        done(ok && s==200?b:QByteArray());
    });
}
void Session::emojiPng(QString numericId,Download done) {
    if(demo || !validId(numericId)) {done({});return;}
    auto req=safeRequest("https://cdn.discordapp.com/emojis/"+numericId+".png?size=32");
    drain(http()->get(req),131072,[done](int s,bool ok,QByteArray b){done(ok && s==200?b:QByteArray());});
}
QNetworkReply *Session::video(QString url,Download done) {
    if(demo || !previewUrl(url)) {done({});return nullptr;}
    auto reply=http()->get(safeRequest(url));
    drain(reply,16*1024*1024,[done](int s,bool ok,QByteArray b){
        done(ok && s==200?b:QByteArray());
    });
    return reply;
}
