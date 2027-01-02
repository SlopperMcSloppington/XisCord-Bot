// SPDX-License-Identifier: GPL-3.0-only
#include "media.hpp"
#include "profile.hpp"
#include <unistd.h>
#include <atomic>
#include <QtCore/qsemaphore.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
static QSize fit(QSize s,QSize bounds) {
    return bounds.width()>=s.width() && bounds.height()>=s.height()?s:
           s.scaled(bounds,Qt::KeepAspectRatio).expandedTo({1,1});
}
int rssKiB() {
    QFile f("/proc/self/statm");
    if(!f.open(QIODevice::ReadOnly)) return 0;
    return int(f.readLine().split(' ').value(1).toLongLong()*sysconf(_SC_PAGESIZE)/1024);
}
Frame decodeFrame(QByteArray data,bool gif,QSize limit) {
    xc::View raw(data.constData(),data.size());
    int frames=gif?int(xc::gif_delays(raw).size()):0;
    auto fmt=gif?(frames?"gif":nullptr):xc::still_format(raw);
    if(!fmt) return {};
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer,fmt);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    QSize size=reader.size();
    auto pixels=qint64(size.width())*size.height();
    if(size.isEmpty() || qMax(size.width(),size.height())>8192 || pixels>5000000 ||
       (raw.substr(0,4)=="\x89PNG" && raw.size()>24 && raw[24]==16 && pixels>2500000)) return {};
    if(frames>1) limit={380,236};
    reader.setScaledSize(fit(size,limit));
    auto image=reader.read();
    if(image.isNull()) return {};
    return {image,frames>1?data:QByteArray()};
}
static QStringList names(Obj o) {
    return {o["filename"].toString().toLower(),QUrl(o["url"].toString()).fileName().toLower(),
        QUrl(o["proxy_url"].toString()).fileName().toLower()};
}
static bool spoiled(Obj o) {
    if(o["is_spoiler"].toBool() || (o["flags"].toInt()&8)) return true;
    for(auto n:names(o)) if(n.startsWith("spoiler_")) return true;
    return false;
}
static bool animated(Obj o) {
    if(o["content_type"].toString().section(';',0,0).toLower()=="image/gif") return true;
    for(auto n:names(o)) if(n.endsWith(".gif")) return true;
    return false;
}
static bool still(QString s) {
    return s.endsWith(".png") || s.endsWith(".webp") || s.endsWith(".jpg") || s.endsWith(".jpeg");
}
static QStringList sources(Obj o,bool demo) {
    if(o["flags"].toInt()&0xf1) return {};
    bool gif=animated(o),image=false;
    QString mime=o["content_type"].toString().toLower().section(';',0,0);
    QString file=o["filename"].toString().toLower();
    for(auto n:names(o)) {
        if(n.endsWith(".gifv") || n.endsWith(".apng")) return {};
        image|=still(n);
    }
    bool binary=mime.isEmpty() || mime=="application/octet-stream";
    bool large=o["size"].toDouble()>xc::preview_limit;
    if(gif) {
        if(large || still(file) || (!binary && mime!="image/gif")) return {};
    } else if(o["is_animated"].toBool() || (!(binary && image) &&
        !QStringList{"image/jpeg","image/png","image/jpg","image/webp"}.contains(mime))) return {};
    QStringList urls;
    if(demo) {
        auto path=o["demo_path"].toString();
        if(!path.isEmpty() && (gif?file.endsWith(".gif"):still(file))) urls<<path;
        return urls;
    }
    QSize size(o["width"].toInt(),o["height"].toInt());
    for(auto key:{"url","proxy_url"}) {
        auto url=o[key].toString();
        if(!previewUrl(url)) continue;
        QUrl u(url);
        if(gif && still(u.fileName().toLower())) continue;
        if(!gif && u.host()=="media.discordapp.net" && !size.isEmpty() && size.width()<=100000 && size.height()<=100000) {
            auto small=fit(size,{960,720});
            if(small!=size) urls.prepend(url+(url.contains('?')?"&":"?")+QString("width=%1&height=%2").arg(small.width()).arg(small.height()));
        }
        if(!large) urls<<url;
    }
    urls.removeDuplicates();
    return urls;
}
Rows Media::embeds(Obj m) {
    Rows out;
    if(m["flags"].toInt()&4) return out;
    for(auto v:m["embeds"].toArray()) {
        auto e=v.toObject();
        auto type=e["type"].toString();
        if(type!="image" && type!="rich" && type!="gifv") continue;
        auto o=e["image"].toObject();
        if(o.isEmpty() && type!="rich") o=e["thumbnail"].toObject();
        if(!o.isEmpty() && (animated(o) || (type!="gifv" && !e["video"].isObject()))) out<<o;
    }
    return out;
}
QWidget *Media::attachment(Obj o,bool embed,bool shown,std::function<void()> onReveal) {
    auto w=panel("attachment");
    auto column=box(w,false,{},3);
    auto show=[=]{
        if(w->property("shown").toBool()) return;
        w->setProperty("shown",true);
        auto urls=economy?QStringList():sources(o,bool(session->demo));
        auto name=o["filename"].toString("Open image");
        auto original=session->demo?o["demo_path"].toString():o["url"].toString();
        if(!session->demo && !previewUrl(original)) original.clear();
        if(!urls.isEmpty()) {
            auto tile=new Tile(this,urls,name,animated(o));
            tile->originalSource=original;
            tiles<<tile;
            column->addWidget(tile,0,Qt::AlignLeft);
            schedule();
        }
        QString suffix=QFileInfo(name).suffix().toLower();
        auto mime=o["content_type"].toString().section(';',0,0);
        if((suffix=="mp4" || suffix=="webm" || mime=="video/mp4" || mime=="video/webm") &&
           (session->demo || previewUrl(o["url"].toString())) && o["size"].toDouble()<=16*1024*1024) {
            auto play=new QPushButton("▶  Play video");
            play->setObjectName("playClip");
            play->setToolTip("Open in the native player · up to 16 MiB");
            connect(play,&QPushButton::clicked,play,[this,o,play]{playClip(o,play);});
            column->addWidget(play,0,Qt::AlignLeft);
        }
        auto link=label(name,"file",true);
        if(!original.isEmpty() && (mime.startsWith("image/") || still(name.toLower()) || animated(o) || !urls.isEmpty())) {
            link->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(link,&QWidget::customContextMenuRequested,link,[this,link,original,name](QPoint p){
                auto menu=new QMenu(link);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                menu->addAction("Save original image…",this,[this,original,name]{saveOriginal(original,name);});
                menu->popup(link->mapToGlobal(p));
            });
        }
        link->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        auto url=o["url"].toString();
        QUrl u(url,QUrl::StrictMode);
        if(u.isValid() && u.scheme()=="https" && u.userInfo().isEmpty() &&
           (embed || u.host()=="cdn.discordapp.com" || u.host()=="media.discordapp.net")) {
            link->setTextFormat(Qt::RichText);
            link->setText("<a style=\"color:#79c6ff\" href=\""+url.toHtmlEscaped()+"\">"+name.toHtmlEscaped()+"</a>");
            connect(link,&QLabel::linkActivated,w,safeLink);
        }
        column->addWidget(link);
    };
    if(spoiled(o) && !shown) {
        auto mask=label();
        mask->setTextFormat(Qt::RichText);
        mask->setTextInteractionFlags(Qt::LinksAccessibleByMouse|Qt::LinksAccessibleByKeyboard);
        mask->setText(spoilerLink(0));
        column->addWidget(mask);
        connect(mask,&QLabel::linkActivated,w,[=]{mask->hide();if(onReveal) onReveal();show();});
    } else show();
    return w;
}
Tile::Tile(Media *m,QStringList sources,QString name,bool animated):
    media(m),urls(sources),title(name),gif(animated) {
    setObjectName("preview");
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this,&QWidget::customContextMenuRequested,this,[this](QPoint p){media->imageMenu(this,mapToGlobal(p));});
    setText("Loading…");
    setFixedSize(100,30);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    badge=new QLabel(this);
    badge->setStyleSheet("background:#16191f;color:white;font-weight:bold;padding:4px;border-radius:4px");
    badge->move(5,5);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents);
    badge->hide();
}
QSize Media::previewBounds() const {
    const int width=thread->viewport()->width();
    return compact?QSize(qBound(96,width-80,320),192):QSize(qBound(96,width-112,380),236);
}
void Tile::present(Frame f) {
    frame=f;
    badge->hide();
    if(f.image.isNull()) { clear(); return; }
    auto s=fit(f.image.size(),media->previewBounds());
    setFixedSize(s);
    setPixmap(QPixmap::fromImage(f.image.scaled(s,Qt::KeepAspectRatio,Qt::SmoothTransformation)));
    if(!f.animation.isEmpty()) {
        badge->setText("▶ GIF");
        badge->adjustSize();
        badge->show();
    }
}
void Tile::mousePressEvent(QMouseEvent *e) {
    if(e->button()==Qt::LeftButton) media->click(this);
    else QLabel::mousePressEvent(e);
}
void Tile::keyPressEvent(QKeyEvent *e) {
    if(e->key()==Qt::Key_Space || e->key()==Qt::Key_Enter || e->key()==Qt::Key_Return) media->click(this);
    else if(e->key()==Qt::Key_Escape) media->stop();
    else QLabel::keyPressEvent(e);
}
Media::Media(QScrollArea *area,Session *s,QObject *parent):QObject(parent),thread(area),session(s) {
    // Large image decodes leave unused pages in the worker arenas. On glibc,
    // ask for these pages back once after a burst, outside the paint path.
    reclaim.setSingleShot(true);
    connect(&reclaim,&QTimer::timeout,this,[this]{
#ifdef __GLIBC__
        if(!active && !movie && player.state()==QProcess::NotRunning && rssKiB()>64*1024) malloc_trim(0);
#endif
    });
    pending.setSingleShot(true);
    connect(&pending,&QTimer::timeout,this,&Media::scan);
    monitor.setTimerType(Qt::VeryCoarseTimer);
    connect(&monitor,&QTimer::timeout,this,&Media::checkPressure);
    monitor.start(3000);
    player.setStandardOutputFile(QProcess::nullDevice());
    player.setStandardErrorFile(QProcess::nullDevice());
    connect(&player,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code){
        if(clipButton) clipButton->setText(code?"Playback failed · retry":"▶  Play video");
        clipButton.clear();clip.reset();
    });
    connect(&player,&QProcess::errorOccurred,this,[this](auto error){
        if(error==QProcess::FailedToStart) {
            if(clipButton) clipButton->setText("Install ffmpeg to play");
            clipButton.clear();clip.reset();
        }
    });
    area->viewport()->installEventFilter(this);
    connect(area->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{schedule();});
    connect(area->verticalScrollBar(),&QScrollBar::rangeChanged,this,[this]{schedule();});
}
bool Media::eventFilter(QObject *,QEvent *e) {
    if(e->type()==QEvent::Hide) {
        stop();monitor.stop();pending.stop();
        for(auto t:tiles) if(t && !t->frame.image.isNull()) t->present({});
        reclaim.start(200);
    }
    if(e->type()==QEvent::Show && !monitor.isActive()) {checkPressure();monitor.start(3000);}
    if(e->type()==QEvent::Resize) {
        for(auto t:tiles) if(t && !t->frame.image.isNull() && t->size()!=fit(t->frame.image.size(),previewBounds())) {
            if(t==playing) stop();
            t->present(t->frame);
        }
    }
    if(e->type()==QEvent::Resize || e->type()==QEvent::Show) schedule();
    return false;
}
void Media::schedule() { if(!tiles.isEmpty() && !pending.isActive() && thread->isVisible()) pending.start(30); }
void Media::scan() {
    auto view=thread->viewport();
    if(!view->isVisible() || thread->window()->isMinimized() || conserving) {stop();return;}
    if(movie && (!playing || !playing->isVisible())) stop();
    if(underPressure()) {checkPressure();return;}
    for(int i=tiles.size()-1;i>=0;--i) {
        auto t=tiles.at(i);
        if(!t) {tiles.removeAt(i);continue;}
        QRect bounds(t->mapTo(view,QPoint()),t->size());
        if(playing==t && !view->rect().intersects(bounds)) stop();
        if(!t->isVisible() || !view->rect().adjusted(0,-90,0,90).intersects(bounds)) {
            if(!t->frame.image.isNull()) t->present({});
            continue;
        }
        if(t->failed || t->loading || !t->frame.image.isNull()) continue;
        auto key=(t->gif?"gif:":"still:")+t->urls.first();
        if(auto hit=cache.object(key)) t->present(*hit);
        else if(inflight.contains(key)) {
            inflight[key]<<t;
            t->loading=true;
        } else if(active<2 && !economy) {
            ++active;
            inflight[key]<<t;
            t->loading=true;
            request(key,t->urls,t->gif,0);
        }
    }
}
bool Media::nearby(Tile *tile) const {
    if(!tile || !tile->isVisible() || thread->window()->isMinimized() || economy || conserving) return false;
    auto view=thread->viewport();
    return view->isAncestorOf(tile) && view->rect().adjusted(0,-90,0,90).intersects(QRect(tile->mapTo(view,QPoint()),tile->size()));
}
bool Media::needsPreview(const QString &key) const {
    auto list=inflight.constFind(key);
    return list!=inflight.cend() && std::any_of(list->cbegin(),list->cend(),[this](const auto &t){return nearby(t);});
}
void Media::finishPreview(const QString &key) {
    --active;
    for(auto t:inflight.take(key)) if(t) t->loading=false;
    schedule();
}
void Media::request(QString key,QStringList urls,bool gif,int i) {
    auto url=urls.at(i);
    bool local=bool(session->demo);
    ++decodeJobs;
    auto file=local?session->demo->localFile(url):Upload{};
    auto decode=[self=QPointer<Media>(this),key,urls,i,gif,local,file](QByteArray bytes){
        // A request may outlive its chat. Release its slot without decoding
        // or asking another media host if every recipient has scrolled away.
        if(!self) return;
        if(!self->needsPreview(key)) {self->finishPreview(key);return;}
        QThreadPool::globalInstance()->start(QRunnable::create([=]() mutable {
            if(local && file && file->unchanged()) bytes=UploadDevice(file).read(xc::preview_limit+1);
            auto frame=decodeFrame(bytes,gif);
            QTimer::singleShot(0,qApp,[=]{if(self) self->decoded(key,urls,gif,i,frame);});
        }));
    };
    if(local) decode({});
    else session->download(url,decode);
}
void Media::decoded(QString key,QStringList urls,bool gif,int i,Frame frame) {
    if(!needsPreview(key)) {finishPreview(key);return;}
    if(frame.image.isNull() && i+1<urls.size()) {
        request(key,urls,gif,i+1);return;
    }
    --active;
    auto targets=inflight.take(key);
    if(!frame.image.isNull())
        cache.insert(key,new Frame(frame),int(frame.image.sizeInBytes())+frame.animation.size());
    for(auto t:targets) if(t) {
        t->loading=false;
        if(!nearby(t)) continue;
        if(frame.image.isNull()) {t->failed=true;t->hide();}
        else t->present(frame);
    }
    schedule();
}
struct Media::GifRun {
    std::atomic_bool cancelled{false};
    QSemaphore next;
    QElapsedTimer clock;
};
void Media::cancelGif() {
    if(!movie)return;
    movie->cancelled=true;
    movie->next.release();
    gifWorker.clear();
    movie.reset();
}
void Media::stop() {
    stopClip();
    if(movie) { cancelGif();reclaim.start(1500); }
    if(playing) playing->present(playing->frame);
    playing=nullptr;
}
void Media::click(Tile *t) {
    bool same=t==playing;
    stop();
    if(same || conserving || t->frame.image.isNull()) return;
    if(t->frame.animation.isEmpty()) {
        auto d=new QDialog(thread);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowTitle(t->title);
        auto l=tool({},"Close preview");
        auto bounds=d->screen()->availableGeometry().size()-QSize(60,80);
        auto size=fit(t->frame.image.size(),bounds);
        l->setStyleSheet("padding:0");
        l->setFixedSize(size);
        l->setIconSize(size);
        l->setIcon(QPixmap::fromImage(t->frame.image));
        l->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(l,&QWidget::customContextMenuRequested,d,[this,l,tile=QPointer<Tile>(t)](QPoint p){
            if(tile) imageMenu(tile,l->mapToGlobal(p));
        });
        connect(l,&QToolButton::clicked,d,&QDialog::accept);
        box(d)->addWidget(l);
        d->open();
        return;
    }
    if(underPressure()) return;
    playing=t;
    t->badge->setText("■ Stop");
    t->badge->adjustSize();
    auto run=movie=std::make_shared<GifRun>();
    run->clock.start();
    gifWorker.setMaxThreadCount(1);
    // One worker, one in-flight frame. The GUI acknowledges each paint only
    // after its minimum display interval. A stopped generation cannot repaint.
    auto self=QPointer<Media>(this);
    constexpr int limit=15000;
    QTimer::singleShot(limit,this,[self,run]{if(self && self->movie==run)self->stop();});
    gifWorker.start(QRunnable::create([self,run,bytes=t->frame.animation,size=t->size()]{
        const auto delays=xc::gif_delays({bytes.constData(),size_t(bytes.size())});
        QBuffer stream;
        stream.setData(bytes);
        stream.open(QIODevice::ReadOnly);
        QImageReader reader(&stream,"gif");
        reader.setAutoDetectImageFormat(false);
        reader.setScaledSize(size);
        for(int delay:delays){
            if(run->cancelled || run->clock.elapsed()>=limit)break;
            const auto image=reader.read();
            if(image.isNull() || run->cancelled)break;
            QTimer::singleShot(0,qApp,[self,run,image,delay]{
                if(!self||self->movie!=run)return;
                auto tile=self->playing;
                auto view=self->thread->viewport();
                if(!tile||!tile->isVisible()||view->window()->isMinimized()||
                   !view->rect().intersects(QRect(tile->mapTo(view,QPoint()),tile->size()))||
                   run->clock.elapsed()>=limit||self->underPressure()){
                    self->stop();return;
                }
                tile->setPixmap(QPixmap::fromImage(image));
                QTimer::singleShot(delay,Qt::PreciseTimer,self.data(),[run]{run->next.release();});
            });
            const int left=limit-int(run->clock.elapsed());
            if(left<=0 || !run->next.tryAcquire(1,left))break;
        }
        QTimer::singleShot(0,qApp,[self,run]{if(self && self->movie==run)self->stop();});
    }));
}
namespace {
constexpr int PhotoKey=Qt::UserRole+100;
bool validHash(const QString &hash) {
    static const QRegularExpression valid(R"(\A[A-Za-z0-9_]{1,128}\z)");
    return valid.match(hash).hasMatch();
}
}
QString Media::userPhoto(const Obj &person) {
    const auto uid=id(person);
    if(!validId(uid))return {};
    const auto hash=person["avatar"].toString();
    if(validHash(hash))return "https://cdn.discordapp.com/avatars/"+uid+"/"+hash+".png?size=128";
    // Only an explicit null means a default avatar. A partial event can omit it.
    if(!person["avatar"].isNull())return {};
    const auto discriminator=person["discriminator"].toString().toUInt();
    const auto index=discriminator?discriminator%5:(uid.toULongLong()>>22)%6;
    return "https://cdn.discordapp.com/embed/avatars/"+QString::number(index)+".png";
}
QString Media::guildPhoto(const QString &guild,const QString &uid,const QString &hash) {
    if(!validId(uid)||!validId(guild)||!validHash(hash))return {};
    return "https://cdn.discordapp.com/guilds/"+guild+"/users/"+uid+"/avatars/"+hash+".png?size=128";
}
bool Media::PhotoTarget::current(const QString &url) const {
    if(!widget)return false;
    if(qobject_cast<QListWidget*>(widget.data()))
        return index.isValid() && index.data(PhotoKey).toString()==url;
    return widget->property("photoUrl").toString()==url;
}
void Media::PhotoTarget::show(const QPixmap &photo) const {
    if(auto l=qobject_cast<QLabel*>(widget.data()))l->setPixmap(photo);
    else if(auto b=qobject_cast<QToolButton*>(widget.data())) {
        b->setIcon(photo);b->setIconSize({size,size});
    } else if(auto list=qobject_cast<QListWidget*>(widget.data())) {
        if(index.isValid())list->model()->setData(index,QIcon(photo),Qt::DecorationRole);
    }
}
void Media::avatar(QWidget *w,Obj o,int size,bool guild) {
    QString url;
    if(!session->demo && !conserving && !economy) {
        const auto hash=o["icon"].toString();
        if(!guild)url=userPhoto(o);
        else if(validId(id(o)) && validHash(hash))
            url="https://cdn.discordapp.com/icons/"+id(o)+"/"+hash+".png?size=128";
    }
    w->setProperty("photoUrl",url);
    loadPhoto({w,{},size},url,guild?titleOf(o):display(o),id(o));
}
void Media::listAvatar(QListWidgetItem *item,const QString &uid,const QString &name,QString url) {
    auto list=item->listWidget();
    if(!list)return;
    if(session->demo || conserving || economy)url.clear();
    // Speaking activity repaints the rows frequently. Bind once per identity,
    // and invalidate the previous request even if the new row has no photo.
    const auto key=uid.isEmpty()?QString():url.isEmpty()?uid+":"+name:url;
    if(item->data(PhotoKey).toString()==key)return;
    item->setData(PhotoKey,key);
    if(uid.isEmpty()){item->setIcon({});return;}
    loadPhoto({list,list->model()->index(list->row(item),0),20},url,name,uid);
}
void Media::loadPhoto(PhotoTarget target,const QString &url,const QString &name,const QString &uid) {
    if(!url.isEmpty())if(auto pm=photos.object(url)) {
        target.show(circle(target.size,{},{},*pm));return;
    }
    target.show(circle(target.size,name,uid));
    if(url.isEmpty())return;
    if(!waiting.contains(url))icons.enqueue(url);
    auto &targets=waiting[url];
    auto same=[&](const PhotoTarget &old){return old.widget==target.widget && old.index==target.index;};
    if(std::none_of(targets.cbegin(),targets.cend(),same))targets.append(target);
    nextIcon();
}
bool Media::needsAvatar(const QVector<PhotoTarget> &targets,const QString &url) {
    return std::any_of(targets.cbegin(),targets.cend(),[&](const auto &t){return t.current(url);});
}
void Media::nextIcon() {
    while(!icons.isEmpty() && loadingIcons<3) {
        auto url=icons.dequeue();
        if(conserving || economy || !needsAvatar(waiting.value(url),url)) {waiting.remove(url);continue;}
        ++loadingIcons;
        auto apply=[self=QPointer<Media>(this),url](Frame frame) {
            if(!self) return;
            --self->loadingIcons;
            auto targets=self->waiting.take(url);
            if(!frame.image.isNull() && needsAvatar(targets,url) && !self->underPressure() && !self->economy) {
                auto pm=QPixmap::fromImage(frame.image);
                self->photos.insert(url,new QPixmap(pm));
                for(const auto &t:targets)if(t.current(url))t.show(circle(t.size,{},{},pm));
            }
            QTimer::singleShot(0,self,&Media::nextIcon);
        };
        // Disk I/O, parsing, resampling and encoding stay off the GUI thread.
        QThreadPool::globalInstance()->start(QRunnable::create([self=QPointer<Media>(this),url,apply]{
            auto saved=decodeFrame(cachedAvatar(url),false,{64,64});
            QTimer::singleShot(0,qApp,[=]{
                if(!self) return;
                if(!saved.image.isNull() || self->economy || self->underPressure() ||
                   !needsAvatar(self->waiting.value(url),url)) {apply(saved);return;}
                self->session->download(url,[apply,url](QByteArray bytes){
                    QThreadPool::globalInstance()->start(QRunnable::create([=]{
                        auto frame=decodeFrame(bytes,false,{64,64});
                        if(!frame.image.isNull()) {
                            QBuffer output;output.open(QIODevice::WriteOnly);
                            if(frame.image.save(&output,"PNG")) saveAvatar(url,output.data());
                        }
                        QTimer::singleShot(0,qApp,[=]{apply(frame);});
                    }));
                },true);
            });
        }));
    }
}
void Media::setEconomy(bool yes) {
    economy=yes;
    if(yes) {
        stop();cache.clear();photos.clear();emojiCache.clear();QPixmapCache::clear();
        for(auto t:tiles) if(t) t->present({});
    }
    QPixmapCache::setCacheLimit(yes?1024:4096);
    schedule();
}
QString Media::avatarFile(const QString &url) {
    auto root=profileFolder(QStandardPaths::GenericCacheLocation);
    if(root.isEmpty()) return {};
    auto hash=QCryptographicHash::hash(url.toUtf8(),QCryptographicHash::Sha256).toHex();
    return root+"/avatars/"+QString::fromLatin1(hash)+".png";
}
QByteArray Media::cachedAvatar(const QString &url) {
    auto path=avatarFile(url);
    QFileInfo info(path);
    if(path.isEmpty() || !info.isFile() || info.isSymLink() || info.size()>65536 ||
       info.lastModified().daysTo(QDateTime::currentDateTime())>=14) return {};
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)) return {};
    auto bytes=f.read(65537);
    if(bytes.size()>65536 || !bytes.startsWith("\x89PNG\r\n\x1a\n")) return {};
    return bytes;
}
void Media::saveAvatar(const QString &url,QByteArray data) {
    auto path=avatarFile(url);
    if(path.isEmpty() || data.size()>65536 || !data.startsWith("\x89PNG\r\n\x1a\n")) return;
    auto dir=QFileInfo(path).dir();
    if(!QDir().mkpath(dir.path()) || QFileInfo(dir.path()).isSymLink()) return;
    QFile::setPermissions(dir.path(),QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);
    QSaveFile f(path);
    if(!f.open(QIODevice::WriteOnly) || !f.setPermissions(QFile::ReadOwner|QFile::WriteOwner) ||
       f.write(data)!=data.size() || !f.commit()) return;
    // Sweep periodically, outside the paint path. Never remove other file types.
    static std::atomic<int> writes{0};
    if((writes++%16)!=0) return;
    auto entries=dir.entryInfoList({"*.png"},QDir::Files|QDir::NoSymLinks,QDir::Time);
    int count=0;
    qint64 bytes=0;
    static const QRegularExpression valid("^[a-f0-9]{64}\\.png$");
    for(auto &entry:entries) {
        if(!valid.match(entry.fileName()).hasMatch()) continue;
        bytes+=entry.size();
        if(++count>368 || bytes>15*1024*1024 || entry.lastModified().daysTo(QDateTime::currentDateTime())>=14)
            QFile::remove(entry.absoluteFilePath());
    }
}
void Media::emoji(QString key,std::function<void(QPixmap)> done) {
    if(!validId(key) || economy || conserving) return;
    if(auto hit=emojiCache.object(key)) {
        done(*hit);
        return;
    }
    if(!emojiWaiting.contains(key)) {
        if(emojiWaiting.size()>=64) return;
        emojiQueue.enqueue(key);
    }
    if(emojiWaiting[key].size()<64) emojiWaiting[key].append(done);
    nextEmoji();
}
void Media::nextEmoji() {
    while(!emojiQueue.isEmpty() && emojiJobs<2) {
        auto key=emojiQueue.dequeue();
        if(economy || conserving) {emojiWaiting.remove(key);continue;}
        ++emojiJobs;
        auto complete=[self=QPointer<Media>(this),key](QByteArray bytes){
            asyncFrame(bytes,{},false,{32,32},[self,key](Frame frame){
                if(!self) return;
                --self->emojiJobs;
                auto callbacks=self->emojiWaiting.take(key);
                // asyncFrame delivers on the GUI thread. Share the decoded
                // 32px pixmap instead of re-encoding a PNG for each button.
                QPixmap icon;
                if(!self->economy && !self->underPressure()) {
                    if(!frame.image.isNull()) icon=QPixmap::fromImage(std::move(frame.image));
                    self->emojiCache.insert(key,new QPixmap(icon));
                }
                for(auto &fn:callbacks) fn(icon);
                QTimer::singleShot(0,self,&Media::nextEmoji);
            });
        };
        if(session->demo) {
            QTimer::singleShot(0,this,[complete]{QFile file(asset("discord_purple"));file.open(QIODevice::ReadOnly);complete(file.readAll());});
        } else session->emojiPng(key,complete);
    }
}
void asyncFrame(QByteArray bytes,Upload file,bool gif,QSize limit,std::function<void(Frame)> done) {
    QThreadPool::globalInstance()->start(QRunnable::create([=]() mutable {
        if(file && file->size<=qint64(xc::preview_limit) && file->unchanged()) {
            UploadDevice input(file);
            bytes=input.read(file->size);
            if(bytes.size()!=file->size) bytes.clear();
        }
        auto frame=decodeFrame(bytes,gif,limit);
        QTimer::singleShot(0,qApp,[=]{done(frame);});
    }));
}
void Media::checkPressure() {
    const int rss=combinedKiB();
    if(!conserving && rss>=budget*1024) {
        conserving=true;
        stop();
        cache.clear();photos.clear();emojiCache.clear();QPixmapCache::clear();
        for(auto t:tiles) if(t) t->present({});
        if(pressureChanged) pressureChanged();
    } else if(conserving && rss<(budget-16)*1024) {conserving=false;schedule();}
}
void Media::imageMenu(Tile *tile,QPoint where) {
    auto frame=tile->frame;
    if(frame.image.isNull()) return;
    auto menu=new QMenu(thread);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto title=QFileInfo(tile->title).completeBaseName().left(90);
    if(title.isEmpty() || title.startsWith('.')) title="image";
    menu->addAction("Copy image",this,[frame]{QApplication::clipboard()->setImage(frame.image);});
    if(!tile->originalSource.isEmpty())
        menu->addAction("Save original image…",this,[this,source=tile->originalSource,name=tile->title]{saveOriginal(source,name);});
    menu->addAction("Save preview as PNG…",this,[this,frame,title]{saveImage(frame.image,title);});
    if(!frame.animation.isEmpty()) menu->addAction("Save animated GIF…",this,[this,frame,title]{
        auto path=QFileDialog::getSaveFileName(thread,"Save GIF",title+".gif","GIF image (*.gif)");
        if(path.isEmpty()) return;
        QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly) || file.write(frame.animation)!=frame.animation.size() || !file.commit())
            QMessageBox::warning(thread,"XisCord","Could not save the GIF.");
    });
    menu->popup(where);
}
void Media::saveImage(QImage image,QString name) {
    auto path=QFileDialog::getSaveFileName(thread,"Save displayed image",name+".png","PNG image (*.png)");
    if(path.isEmpty()) return;
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly) || !image.save(&file,"PNG") || !file.commit())
        QMessageBox::warning(thread,"XisCord","Could not save the image.");
}
