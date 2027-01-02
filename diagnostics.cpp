// SPDX-License-Identifier: GPL-3.0-only
#include "diagnostics.hpp"
#include "version.hpp"
#include "state.hpp"
#include "widgets.hpp"
#include <QElapsedTimer>
#include <cstdarg>

namespace diagnostics {
namespace {
std::FILE *output=nullptr,*duplicate=nullptr;
bool remember=false;
int remaining=maxLogBytes;
QQueue<QByteArray> history;
QByteArray current;
// Only fixed labels and validated numbers are written. Duplicate this
// stream directly, without capturing Qt messages or child-process output.
void write(const char *format,...){
    va_list args;
    va_start(args,format);
    char field[192];
    const int count=std::vsnprintf(field,sizeof(field),format,args);
    va_end(args);
    if(count<=0 || size_t(count)>=sizeof(field))return;
    std::fwrite(field,1,size_t(count),output);
    if(duplicate && remaining>=count){
        remaining-=count;
        std::fwrite(field,1,size_t(count),duplicate);
    }else remaining=0;
    if(remember)current.append(field,count);
}
QElapsedTimer sinceStart;

const char *name(Request request){
    switch(request){
    case Request::Login:return "login";
    case Request::CheckLogin:return "check-login";
    case Request::Servers:return "servers";
    case Request::Channels:return "channels";
    case Request::Messages:return "messages";
    case Request::Api:return "api";
    case Request::Gateway:return "gateway-handshake";
    }
    return "api";
}
const char *name(Event phase){
    switch(phase){
    case Event::LoginInputRejected:return "login-input-rejected";
    case Event::ChatPaused:return "chat-paused";
    case Event::VoiceDisabled:return "voice-disabled";
    case Event::VoiceAuthRejected:return "voice-auth-rejected";
    case Event::GatewayOpening:return "gateway-opening";
    case Event::GatewayReady:return "gateway-ready";
    case Event::GatewayInvalidSession:return "gateway-invalid-session";
    case Event::GatewayAccountMismatch:return "gateway-account-mismatch";
    case Event::GatewayInvalidReady:return "gateway-invalid-ready";
    case Event::GatewayLoginChanged:return "gateway-login-changed";
    case Event::VoiceJoining:return "voice-joining";
    case Event::VoiceTransport:return "voice-transport";
    case Event::VoiceReady:return "voice-ready";
    case Event::VoiceFailed:return "voice-failed";
    case Event::SharedGateway:return "shared-gateway";
    case Event::GatewayHello:return "gateway-hello";
    case Event::GatewayIdentify:return "gateway-identify";
    case Event::GatewayResuming:return "gateway-resume";
    case Event::GatewayResumed:return "gateway-resumed";
    case Event::GatewayHeartbeat:return "gateway-first-ack";
    case Event::GatewayMissed:return "gateway-missed-ack";
    case Event::GatewayTimeout:return "gateway-timeout";
    case Event::GatewayDisconnected:return "gateway-disconnected";
    case Event::GatewayRetry:return "gateway-retry";
    case Event::GatewayStopped:return "gateway-stopped";
    case Event::GatewayBadFrame:return "gateway-bad-frame";
    case Event::GatewayBadResume:return "gateway-invalid-resume-host";
    case Event::ChatPolling:return "chat-polling";
    case Event::ChatLive:return "chat-live";
    case Event::VoiceLeave:return "voice-leave";
    case Event::VoiceLeft:return "voice-left";
    case Event::VoiceLeaveTimeout:return "voice-leave-timeout";
    case Event::VoiceState:return "voice-state";
    case Event::VoiceServer:return "voice-server";
    case Event::VoiceWorker:return "voice-worker";
    case Event::VoiceWebsocket:return "voice-websocket";
    case Event::VoiceHello:return "voice-hello";
    case Event::VoiceDiscovery:return "voice-udp-discovery";
    case Event::VoiceDiscovered:return "voice-udp-ready";
    case Event::VoiceSecuring:return "voice-securing";
    case Event::VoiceTimeout:return "voice-timeout";
    case Event::VoiceReceived:return "voice-first-rx";
    case Event::VoiceSent:return "voice-first-tx";
    case Event::VoiceMic:return "mic-unavailable";
    case Event::VoiceOutput:return "output-unavailable";
    case Event::VoiceStopped:return "voice-worker-stopped";
    case Event::VoiceReconnecting:return "voice-reconnecting";
    case Event::VoiceDnsError:return "voice-dns-error";
    case Event::VoiceConnectError:return "voice-connect-error";
    case Event::VoiceEndpointError:return "voice-endpoint-error";
    case Event::VoiceEndpointMissing:return "voice-endpoint-missing";
    case Event::VoiceEndpointSyntax:return "voice-endpoint-syntax";
    case Event::VoiceEndpointScheme:return "voice-endpoint-scheme";
    case Event::VoiceEndpointPath:return "voice-endpoint-path";
    case Event::VoiceEndpointQuery:return "voice-endpoint-query";
    case Event::VoiceEndpointHost:return "voice-endpoint-host";
    case Event::VoiceEndpointDomain:return "voice-endpoint-domain";
    case Event::VoiceEndpointPort:return "voice-endpoint-port";
    case Event::VoiceEndpointAddress:return "voice-endpoint-address";
    case Event::VoiceTlsError:return "voice-tls-error";
    case Event::VoiceUpgradeError:return "voice-upgrade-error";
    case Event::VoiceEndpointNormalized:return "voice-endpoint-normalized";
    case Event::VoiceEndpointOk:return "voice-endpoint-ok";
    case Event::VoiceResolved:return "voice-resolved";
    case Event::VoiceDiscoveryError:return "voice-discovery-error";
    case Event::VoiceUdpError:return "voice-udp-error";
    case Event::VoiceProtocolError:return "voice-protocol-error";
    case Event::VoiceEncryptionError:return "voice-encryption-error";
    case Event::VoiceGroupReset:return "voice-group-reset";
    case Event::VoiceGroupRetry:return "voice-group-retry";
    case Event::VoiceGroupRestored:return "voice-group-restored";
    case Event::VoiceGroupTimeout:return "voice-group-timeout";
    case Event::VoiceGroupLimit:return "voice-group-limit";
    case Event::VoiceTransitionError:return "voice-transition-error";
    case Event::VoiceProposalError:return "voice-proposal-error";
    case Event::VoiceNetworkError:return "voice-network-error";
    case Event::VoiceRemoved:return "voice-removed";
    case Event::VoiceCodecError:return "voice-codec-error";
    case Event::VoiceCapacity:return "voice-capacity";
    case Event::VoicePeerError:return "voice-peer-error";
    case Event::VoiceSetupError:return "voice-setup-error";
    case Event::VoiceTransportTimeout:return "voice-transport-timeout";
    }
    return "unknown";
}
void prefix(const char *label){
    write("XC-DIAG +%lldms %s",static_cast<long long>(sinceStart.elapsed()),label);
}
void finish(){
    write("\n");
    std::fflush(output);
    if(duplicate)std::fflush(duplicate);
    if(remember){
        if(history.size()==100)history.dequeue();
        history.enqueue(current);
        current.clear();
    }
}
}
bool active(){return output!=nullptr;}
void start(std::FILE *stream,std::FILE *copy,bool live){
    output=stream;duplicate=copy;remaining=maxLogBytes;
    remember=live && stream;
    current.clear();history.clear();
    if(!output)return;
    sinceStart.start();
    prefix("start");
    write(" version=%s",xiscordVersion);
    finish();
}
void response(Request request,int status,int code,long long elapsedMs){
    if(!output)return;
    prefix(name(request));
    if(status>=100 && status<=599)write(" http=%d",status);
    else write(" no-http-status");
    if(status>=400 && status<=599 && code>=0 && code<=999999)write(" code=%d",code);
    if(elapsedMs>=0)write(" elapsed=%lldms",elapsedMs);
    finish();
}
void event(Event phase){
    if(!output)return;
    prefix(name(phase));
    finish();
}
void closed(int closeCode,bool media){
    if(!output)return;
    prefix(media?"voice-closed":"gateway-closed");
    if(closeCode>=1000 && closeCode<=4999)write(" close=%d",closeCode);
    finish();
}
}

// A snapshot stays still while someone selects lines. Never read from a
// file path or copy the clipboard until the user explicitly requests it.
void diagnostics::show(QWidget *parent){
    if(auto existing=parent->findChild<QDialog*>("liveDiagnostics")){
        existing->raise();existing->activateWindow();return;
    }
    auto panel=new QDialog(parent);
    panel->setObjectName("liveDiagnostics");
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle("XisCord Bot  ·  Call diagnostics");
    panel->resize(QSize(660,400).boundedTo(parent->screen()->availableGeometry().size()-QSize(28,60)));
    auto layout=box(panel,false,{18,16,18,16},10);
    layout->addWidget(label("Call diagnostics","header"));
    layout->addWidget(label("Last 100 events from this run. Refresh to see new events. No tokens, message text or audio are recorded here.","hint",true));
    auto text=new QPlainTextEdit;
    text->setObjectName("liveTrace");text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setStyleSheet("QPlainTextEdit {font-family:monospace; font-size:13px; color:#e6edf3; background:#23262b; border-radius:4px; padding:5px;}");
    layout->addWidget(text,1);
    auto bottom=box(nullptr,true,{},8);layout->addLayout(bottom);
    auto reload=new QPushButton("Refresh"),copy=new QPushButton("Copy last 30"),close=new QPushButton("Close");
    bottom->addWidget(reload);bottom->addWidget(copy);bottom->addStretch(1);bottom->addWidget(close);
    auto refresh=[text,copy]{
        QByteArray all,last;
        for(int i=0;i<history.size();++i){
            all+=history.at(i);
            if(i>=history.size()-30)last+=history.at(i);
        }
        text->setPlainText(QString::fromLatin1(all).trimmed());
        text->moveCursor(QTextCursor::End);
        copy->setProperty("excerpt",last);
        copy->setEnabled(!last.isEmpty());
        copy->setText("Copy last 30");
    };
    QObject::connect(reload,&QPushButton::clicked,panel,refresh);
    QObject::connect(copy,&QPushButton::clicked,panel,[copy]{
        QApplication::clipboard()->setText(QString::fromLatin1(copy->property("excerpt").toByteArray()));
        copy->setText("Copied");
    });
    QObject::connect(close,&QPushButton::clicked,panel,&QDialog::accept);
    refresh();panel->show();
}
