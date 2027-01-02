// SPDX-License-Identifier: GPL-3.0-only
#include "media.hpp"
namespace {
constexpr int videoLimit=16*1024*1024;
}
Media::~Media() {
    cancelGif();
    stopClip();
}
void Media::stopClip() {
    ++clipTicket;
    if(clipReply && !clipReply->isFinished()) clipReply->abort();
    clipReply.clear();
    if(clipButton) clipButton->setText("▶  Play video");
    clipButton.clear();
    if(player.state()!=QProcess::NotRunning) {
        player.kill();
        player.waitForFinished(500);
    }
    clip.reset();
}
void Media::playClip(Obj item,QPushButton *button) {
    if(clipButton==button) {stopClip();return;}
    stop();
    if(underPressure()) {button->setText("Low memory · retry");return;}
    if(QStandardPaths::findExecutable("ffplay").isEmpty()) {button->setText("Install ffmpeg to play");return;}
    auto token=clipTicket;
    clipButton=button;
    button->setText("Loading video…  Cancel");
    auto complete=[self=QPointer<Media>(this),target=QPointer<QPushButton>(button),token](QByteArray bytes){
        if(self && target && self->clipTicket==token) self->launchClip(bytes,target,token);
    };
    if(session->demo) {
        auto file=session->demo->localFile(item["demo_path"].toString());
        QThreadPool::globalInstance()->start(QRunnable::create([file,complete]{
            QByteArray bytes;
            if(file && file->unchanged()) bytes=UploadDevice(file).read(videoLimit+1);
            QTimer::singleShot(0,qApp,[bytes,complete]{complete(bytes);});
        }));
    } else clipReply=session->video(item["url"].toString(),complete);
}
void Media::launchClip(QByteArray bytes,QPointer<QPushButton> button,int ticket) {
    if(!button || ticket!=clipTicket) return;
    auto fail=[this,button]{button->setText("Video unavailable · retry");clipButton.clear();clip.reset();};
    const bool webm=bytes.startsWith("\x1a\x45\xdf\xa3") && bytes.left(128).contains("webm");
    const bool mp4=bytes.mid(4,4)=="ftyp";
    if((!webm && !mp4) || bytes.size()>videoLimit || underPressure() || !button->isVisible()) {fail();return;}
    clip=std::make_shared<QTemporaryFile>(QDir::tempPath()+"/xiscord-video-XXXXXX"+(webm?".webm":".mp4"));
    if(!clip->open() || clip->write(bytes)!=bytes.size() || !clip->flush()) {fail();return;}
    clip->close();
    // The player sees only our private local copy. No remote URL, API header
    // or user-supplied filename is passed to it. Limit playback to one clip.
    // Decoder threads and the video filter pool have separate limits.
    QStringList options{"-autoexit","-hide_banner","-loglevel","error","-nostats","-threads","1",
                        "-filter_threads","1",
                        "-window_title","XisCord · Video","-x","640","-protocol_whitelist","file",
                        "-f",webm?"matroska":"mov","-i",clip->fileName()};
    button->setText("■  Stop video");
    player.start(QStandardPaths::findExecutable("ffplay"),options);
}
