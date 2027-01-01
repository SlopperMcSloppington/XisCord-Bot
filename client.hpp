// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "qt.hpp"
#include "native/upload.hpp"
using Obj = QJsonObject;
using Array = QJsonArray;
using Rows = QVector<Obj>;
inline QString str(const std::string &s) { return QString::fromStdString(s); }
inline QString id(const Obj &o) { return o[QStringLiteral("id")].toString(); }
// Snowflakes stay decimal in the UI. Match the native comparisons without
// allocating two temporary UTF-8 strings per comparison during a page sort.
inline bool validId(const QString &s) {
    if(s.isEmpty() || s.size()>20) return false;
    bool positive=false;
    for(const QChar ch:s) {
        const auto n=ch.unicode();
        if(n<'0' || n>'9') return false;
        positive|=n!='0';
    }
    return positive;
}
inline bool earlier(const QString &a,const QString &b) {
    QStringView x(a),y(b);
    while(x.size()>1 && x.front()=='0') x=x.mid(1);
    while(y.size()>1 && y.front()=='0') y=y.mid(1);
    return x.size()==y.size()?x<y:x.size()<y.size();
}
inline QString display(const Obj &o) {
    auto name=o[QStringLiteral("global_name")].toString();
    if(name.isEmpty()) name=o[QStringLiteral("username")].toString();
    return name.isEmpty()?QString("Unknown"):name;
}
inline QString titleOf(const Obj &o) {
    auto name=o[QStringLiteral("name")].toString();
    if(!name.isEmpty()) return name;
    const auto users=o[QStringLiteral("recipients")].toArray();
    if(users.size()==1 && users.first().isObject()) return display(users.first().toObject());
    QStringList names;
    for(auto u:users) if(u.isObject()) names<<display(u.toObject());
    return names.isEmpty()?QString("DM"):names.join(", ");
}
inline QString rootPath() {
    static const QString root=[] {
        QDir dir(QCoreApplication::applicationDirPath());
        return dir.exists("theme.qss")?dir.path():QDir::cleanPath(dir.absoluteFilePath("../share/xiscord-app"));
    }();
    return root;
}
inline QString asset(QString name) { return rootPath()+"/assets/"+name+".png"; }
inline QString channelRoute(QString server) {
    return "/guilds/"+server+"/channels";
}
inline QString route(QString channel) { return "/channels/"+channel+"/messages"; }
struct Response {
    QJsonValue data;
    QString error, kind;
    Response(QJsonValue d={}, QString e={}, QString k={}):data(d),error(e),kind(k){}
    bool ok() const { return error.isEmpty(); }
    bool unauthorized() const {return kind=="unauthorized";}
    bool denied() const { return kind=="access" || unauthorized(); }
};
using Done=std::function<void(Response)>;
using Download=std::function<void(QByteArray)>;
// The path is a label only. Uploads and previews share a private snapshot.
class Attachment;
using Upload=std::shared_ptr<const Attachment>;
using Uploads=QVector<Upload>;
class Attachment final {
    xc::FileSnapshot snapshot;
    Attachment()=default;
    friend class UploadDevice;
public:
    static constexpr qint64 limit=xc::FileSnapshot::limit;
    QString path,name;
    QByteArray digest;
    qint64 size=0;
    quint64 selection=0;
    Attachment(const Attachment &)=delete;
    Attachment &operator=(const Attachment &)=delete;
    static Upload open(const QString &path,const QTemporaryFile *paste=nullptr,
                       qint64 maxSize=limit,QString *error=nullptr);
    bool unchanged() const;
};

// Each consumer has its own position, including concurrent thumbnail reads.
class UploadDevice final : public QIODevice {
    Upload file;
    qint64 readData(char *data,qint64 length) override;
    qint64 writeData(const char *,qint64) override {return -1;}
public:
    explicit UploadDevice(Upload input,QObject *parent=nullptr)
        :QIODevice(parent),file(std::move(input)) {open(ReadOnly|Unbuffered);}
    qint64 size() const override {return file->size;}
};
QString emojiCode(const Obj &emoji);
Array changedReaction(Array rows, Obj emoji, bool add, bool mine);
bool previewUrl(const QString &value);
Rows ordered(Array input,QString channel,QString after={});
Obj payload(QString text,QString reply={},bool edit=false);

class Demo {
    Obj db;
    Uploads recentUploads;
    int serial=90000;
    Obj message(Obj author,QString cid,QString text);
public:
    Demo();
    Obj me, statuses;
    QString initial;
    QHash<QString,Rows> history;
    Array directChannels() const {return db.value("dms").toArray();}
    Obj simulate(QString current);
    Upload localFile(const QString &key) const;
    Response request(QString path,QByteArray method,Obj body,Uploads files);
};

struct Transfer {
    QPointer<QNetworkReply> reply;
    bool cancelled=false;
    int percent=-1;
    QString label;
    std::function<void()> progress;
    void cancel() {
        cancelled=true;
        if(reply && !reply->isFinished()) reply->abort();
    }
};
using Job=std::shared_ptr<Transfer>;
class Session final : public QObject {
    friend class Gateway;
    QNetworkAccessManager *manager=nullptr;
    QNetworkAccessManager *http() {
        if(!manager)manager=new QNetworkAccessManager(this);
        return manager;
    }
    bool paused=false,checking=false,rejected=false,changed=false;
    void pauseLogin(bool loginChanged);
    quint64 authGeneration=0;
    QByteArray token,gatewayUrl;
    QElapsedTimer clock;
    qint64 pause=0;
    void drain(QNetworkReply *reply,int limit,std::function<void(int,bool,QByteArray)> done);
public:
    explicit Session(QObject *parent=nullptr,QNetworkAccessManager *transport=nullptr):
        QObject(parent),manager(transport){
        if(manager)manager->setParent(this);
        clock.start();
    }
    bool messageContent=false;
    std::unique_ptr<Demo> demo;
    Obj me;
    int latencyMs=-1;
    int delay() const {return int(qMax<qint64>(0,pause-clock.elapsed()));}
    bool containsSecret(QString s) const {return !token.isEmpty() && s.toUtf8().contains(token.split(' ').last());}
    QByteArray verifiedBot() const {
        return validId(id(me)) && me.value("bot").toBool() && token.startsWith("Bot ")?token.mid(4):QByteArray();
    }
    std::function<void()> onAuthPaused,onBotReady;
    bool sharedGateway() const {return true;}
    bool nativeVoiceAvailable() const {return !paused && !verifiedBot().isEmpty();}
    bool authPaused() const {return paused;}
    bool loginChanged() const {return changed;}
    bool acceptVoiceReady(const Obj &data);
    bool canCheckLogin() const {return paused&&!checking&&!rejected;}
    void checkLogin(Done done);
    void login(QByteArray value,Done done);
    void call(QString path,Done done,QByteArray method="GET",Obj body={},Uploads files={},Job job={});
    void download(QString url,Download done,bool avatar=false);
    void original(QString source,QString path,std::function<void(bool)> done);
    QNetworkReply *requestOriginal(const QString &url);
    void emojiPng(QString numericId,Download done);
    QNetworkReply *video(QString url,Download done);
};

