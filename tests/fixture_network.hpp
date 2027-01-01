// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "window.hpp"
#include "voice/controller.hpp"
#include "diagnostics.hpp"
#include "gateway.hpp"
#include <cstring>
#include "gateway_fixture.hpp"
// Intercept all calls inside Qt, including the initial identity check.
// A local JSON fixture supplies responses. No socket or credential is used.
class FixtureReply final : public QNetworkReply {
    QByteArray body;
    qint64 pos=0;
public:
    FixtureReply(QNetworkAccessManager *owner,QNetworkAccessManager::Operation op,
                 QNetworkRequest req,int status,QByteArray bytes,int delay=1):QNetworkReply(owner),body(bytes) {
        setOperation(op);setRequest(req);setUrl(req.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute,status);
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        QTimer::singleShot(delay,this,[this]{
            if(isFinished()) return;
            if(!body.isEmpty()) readyRead();
            if(!isFinished()) {setFinished(true);finished();}
        });
    }
    void abort() override {
        if(isFinished()) return;
        setError(QNetworkReply::OperationCanceledError,"Cancelled");
        setFinished(true);finished();
    }
    bool isSequential() const override {return true;}
    qint64 bytesAvailable() const override {return body.size()-pos+QNetworkReply::bytesAvailable();}
    qint64 readData(char *out,qint64 size) override {
        auto n=qMin(size,body.size()-pos);
        if(n<=0) return -1;
        std::memcpy(out,body.constData()+pos,size_t(n));pos+=n;
        return n;
    }
};
class FixtureNetwork final : public QNetworkAccessManager {
public:
    Demo demo;
    QStringList paths,avatarPaths,emojiPaths;
    QHash<QString,QColor> photos;
    int force=0,lag=1,postFailure=0;
    bool noServers=false;
    int guildCount=0;
    bool repeatPage=false;
    FixtureNetwork(){demo.me["bot"]=true;}
    Obj gateway{{"url","wss://gateway.discord.gg"},{"session_start_limit",Obj{{"remaining",10}}}};
    bool loseReply=false;
    QVector<Obj> posts;
    QHash<QString,Obj> accepted;
    QByteArray multipart,originalBytes;
    QStringList dmOpens;
    Obj dmOverride;
    bool dmDenied=false;
    QNetworkReply *createRequest(Operation op,const QNetworkRequest &req,QIODevice *out) override {
        auto url=req.url();
        CHECK(req.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt()==int(QNetworkRequest::ManualRedirectPolicy));
        CHECK(req.attribute(QNetworkRequest::CookieLoadControlAttribute).toInt()==int(QNetworkRequest::Manual));
        CHECK(req.attribute(QNetworkRequest::AuthenticationReuseAttribute).toInt()==int(QNetworkRequest::Manual));
        CHECK(url.scheme()=="https");
        if(url.host()=="cdn.discordapp.com") {
            CHECK(!req.hasRawHeader("Authorization"));
            if(url.path().startsWith("/emojis/"))emojiPaths.append(url.path());
            if(url.path().contains("/avatars/")){
                const auto path=url.path();
                avatarPaths.append(path);
                if(photos.contains(path)){
                    QImage image(40,40,QImage::Format_RGB32);image.fill(photos.value(path));
                    QBuffer png;CHECK(png.open(QIODevice::WriteOnly) && image.save(&png,"PNG"));
                    return new FixtureReply(this,op,req,200,png.data(),path.endsWith("/slow.png")?120:1);
                }
            }
            if(url.path().endsWith("original.png")) return new FixtureReply(this,op,req,200,originalBytes);
            return new FixtureReply(this,op,req,200,"fixture");
        }
        CHECK(url.host()=="discord.com" && url.path().startsWith("/api/v10/"));
        CHECK(req.rawHeader("Authorization")=="Bot synthetic.test.credential");
        auto path=url.path().mid(8)+(url.hasQuery()?"?"+url.query():QString());
        paths.append(path);
        if(force==401) return new FixtureReply(this,op,req,401,
            R"({"code":0,"message":"synthetic.test.credential private message 1234567890123456789","debug":"Authorization"})");
        if(force) return new FixtureReply(this,op,req,force,"{\"retry_after\":2,\"code\":10008}");
        auto method=req.attribute(QNetworkRequest::CustomVerbAttribute).toByteArray();
        if(method.isEmpty()) method=op==GetOperation?"GET":op==DeleteOperation?"DELETE":"POST";
        auto raw=out?out->readAll():QByteArray();
        if(raw.contains("name=\"payload_json\"")) multipart=raw;
        auto body=QJsonDocument::fromJson(raw).object();
        CHECK(!path.contains("/call/") && path!="/guilds/dm/channels");
        if(path=="/users/@me/channels"){
            CHECK(method=="POST" && body.size()==1 && validId(body.value("recipient_id").toString()));
            dmOpens.append(body.value("recipient_id").toString());
            if(dmDenied)return new FixtureReply(this,op,req,403,R"({"code":50007})");
            if(!dmOverride.isEmpty())return new FixtureReply(this,op,req,200,QJsonDocument(dmOverride).toJson());
        }
        if(path=="/gateway/bot")return new FixtureReply(this,op,req,200,QJsonDocument(gateway).toJson());
        if(guildCount && path.startsWith("/users/@me/guilds")){
            int after=repeatPage?0:QUrlQuery(url).queryItemValue("after").toInt();
            Array page;
            for(int n=qMax(10,after+1);n<10+guildCount && page.size()<200;++n)
                page.append(Obj{{"id",QString::number(n)},{"name","Example server"}});
            return new FixtureReply(this,op,req,200,QJsonDocument(page).toJson());
        }
        if(noServers && path.startsWith("/users/@me/guilds"))return new FixtureReply(this,op,req,200,"[]");
        const auto nonce=body["nonce"].toString();
        if(method=="POST" && !nonce.isEmpty()) {
            posts.append(body);
            if(postFailure) return new FixtureReply(this,op,req,postFailure,"{}");
            if(body["enforce_nonce"].toBool() && accepted.contains(nonce))
                return new FixtureReply(this,op,req,200,QJsonDocument(accepted[nonce]).toJson());
        }
        auto r=demo.request(path,method,body,{});
        if(method=="POST" && !nonce.isEmpty() && r.ok()) {
            auto message=r.data.toObject();message["nonce"]=nonce;
            demo.history[message["channel_id"].toString()].last()=message;
            accepted[nonce]=message;r.data=message;
            if(loseReply) {loseReply=false;return new FixtureReply(this,op,req,503,"{}");}
        }
        auto doc=r.data.isArray()?QJsonDocument(r.data.toArray()):QJsonDocument(r.data.toObject());
        return new FixtureReply(this,op,req,r.ok()?200:404,doc.toJson(QJsonDocument::Compact),method=="POST"?lag:1);
    }
};
