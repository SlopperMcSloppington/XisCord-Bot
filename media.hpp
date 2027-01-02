// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "widgets.hpp"
#include <QtCore/qabstractitemmodel.h>
struct Frame {
    QImage image;
    QByteArray animation;
};
Frame decodeFrame(QByteArray data,bool gif,QSize limit={960,720});
int rssKiB();
void asyncFrame(QByteArray bytes,Upload file,bool gif,QSize limit,std::function<void(Frame)> done);
class Media;
class Tile final : public QLabel {
public:
    Media *media;
    QStringList urls;
    QString title,originalSource;
    bool gif=false,loading=false,failed=false;
    Frame frame;
    QLabel *badge;
    Tile(Media *m,QStringList sources,QString title,bool gif);
    void present(Frame f);
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
};
class Media final : public QObject {
    QCache<QString,Frame> cache{8*1024*1024};
    QCache<QString,QPixmap> photos{256};
    struct PhotoTarget {
        QPointer<QWidget> widget;
        QPersistentModelIndex index;
        int size;
        bool current(const QString &url) const;
        void show(const QPixmap &photo) const;
    };
    QHash<QString,QVector<PhotoTarget>> waiting;
    static bool needsAvatar(const QVector<PhotoTarget> &targets,const QString &url);
    void loadPhoto(PhotoTarget target,const QString &url,const QString &name,const QString &uid);
    QQueue<QString> icons;
    int active=0,loadingIcons=0;
    QHash<QString,QVector<QPointer<Tile>>> inflight;

    QHash<QString,QVector<std::function<void(QPixmap)>>> emojiWaiting;
    QCache<QString,QPixmap> emojiCache{128};
    QQueue<QString> emojiQueue;
    int emojiJobs=0;
    void nextEmoji();
    void playClip(Obj item,QPushButton *button);
    void launchClip(QByteArray bytes,QPointer<QPushButton> button,int ticket);
    std::shared_ptr<QTemporaryFile> clip;
    QPointer<QPushButton> clipButton;
    QPointer<QNetworkReply> clipReply;
    int clipTicket=0;
    void stopClip();
    QTimer pending,monitor,reclaim;
    bool nearby(Tile *tile) const;
    bool needsPreview(const QString &key) const;
    void finishPreview(const QString &key);
    QScrollArea *thread;
    Session *session;
    void scan();
    void nextIcon();
    void request(QString key,QStringList urls,bool gif,int index);
    void decoded(QString key,QStringList urls,bool gif,int index,Frame frame);
    bool eventFilter(QObject *,QEvent *event) override;
public:
    Media(QScrollArea *area,Session *session,QObject *parent);
    QPointer<Tile> playing;
private:
    struct GifRun;
    std::shared_ptr<GifRun> movie;
    QThreadPool gifWorker;
    void cancelGif();
public:
    bool conserving=false,economy=false,compact=false;
    QSize previewBounds() const;
    int budget=160;
    int voiceKiB=0;
    int combinedKiB() const {return rssKiB()+voiceKiB;}
    bool underPressure() const {return conserving || combinedKiB()>=budget*1024;}
    std::function<void()> pressureChanged;
    void checkPressure();
    void saveImage(QImage image,QString name);
    void saveOriginal(QString source,QString name);
    bool savingOriginal=false;
    void imageMenu(Tile *tile,QPoint where);
    quint64 decodeJobs=0;
    QProcess player;
    ~Media() override;
    void setEconomy(bool yes);
    void emoji(QString numericId,std::function<void(QPixmap)> done);
    static QString avatarFile(const QString &url);
    static void saveAvatar(const QString &url,QByteArray data);
    static QByteArray cachedAvatar(const QString &url);
    QVector<QPointer<Tile>> tiles;
    void schedule();
    void stop();
    void click(Tile *tile);
    static QString userPhoto(const Obj &user);
    static QString guildPhoto(const QString &guild,const QString &uid,const QString &hash);
    void listAvatar(QListWidgetItem *item,const QString &uid,const QString &name,QString url);
    void avatar(QWidget *widget,Obj o,int size,bool guild=false);
    QWidget *attachment(Obj item,bool embed=false,bool shown=false,std::function<void()> onReveal={});
    static Rows embeds(Obj message);
};
