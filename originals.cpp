// SPDX-License-Identifier: GPL-3.0-only
#include "media.hpp"
namespace {
// A QSaveFile only replaces the destination after a successful response.
// Copy the encoded image unchanged, without decoding it or retaining it in RAM.
class OriginalFile {
    QSaveFile destination;
    QByteArray header;
    qint64 count=0;
    bool failed=false;
public:
    explicit OriginalFile(const QString &path):destination(path){}
    bool open() {
        return destination.open(QIODevice::WriteOnly) &&
               destination.setPermissions(QFile::ReadOwner|QFile::WriteOwner);
    }
    bool consume(QIODevice *in) {
        if(failed) return false;
        while(in->bytesAvailable()>0) {
            auto data=in->read(64*1024);
            count+=data.size();
            if(data.isEmpty() || count>512LL*1024*1024 || destination.write(data)!=data.size()) {
                failed=true;
                return false;
            }
            if(header.size()<16) header+=data.left(16-header.size());
        }
        return true;
    }
    bool finish() {
        if(failed || count<16) return false;
        const bool image=header.startsWith("\x89PNG\r\n\x1a\n") || header.startsWith("\xff\xd8\xff") ||
            header.startsWith("GIF89a") || header.startsWith("GIF87a") ||
            (header.startsWith("RIFF") && header.mid(8,4)=="WEBP");
        return image && destination.commit();
    }
};
}
void Session::original(QString source,QString path,std::function<void(bool)> done) {
    if(demo) {
        auto file=demo->localFile(source);
        if(!file || !file->unchanged()) {done(false);return;}
        QThreadPool::globalInstance()->start(QRunnable::create([=]{
            UploadDevice input(file);
            OriginalFile output(path);
            bool ok=output.open() && output.consume(&input) && input.atEnd() && output.finish();
            QTimer::singleShot(0,qApp,[done,ok]{done(ok);});
        }));
        return;
    }
    auto output=std::make_shared<OriginalFile>(path);
    if(!previewUrl(source) || !output->open()) {done(false);return;}
    auto reply=requestOriginal(source);
    if(!reply) {done(false);return;}
    reply->setReadBufferSize(65536);
    connect(reply,&QIODevice::readyRead,this,[reply,output]{
        if(!output->consume(reply) && !reply->isFinished()) reply->abort();
    });
    connect(reply,&QNetworkReply::finished,this,[reply,output,done]{
        auto ok=reply->error()==QNetworkReply::NoError &&
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200 &&
                output->consume(reply) && output->finish();
        reply->deleteLater();done(ok);
    });
}
void Media::saveOriginal(QString source,QString name) {
    if(savingOriginal) {QApplication::beep();return;}
    auto safeName=QFileInfo(name).fileName();
    static const QRegularExpression image(R"(\.(?:png|jpe?g|webp|gif)$)",QRegularExpression::CaseInsensitiveOption);
    if(!image.match(safeName).hasMatch()) safeName=QUrl(source).fileName();
    if(!image.match(safeName).hasMatch() || safeName.startsWith('.')) safeName="image";
    auto path=QFileDialog::getSaveFileName(thread,"Save original image",safeName);
    if(path.isEmpty()) return;
    savingOriginal=true;
    session->original(source,path,[self=QPointer<Media>(this)](bool ok){
        if(!self) return;
        self->savingOriginal=false;
        if(!ok) QMessageBox::warning(self->thread,"Save original","Could not save this image. Check the destination and try refreshing the chat.");
    });
}
