// SPDX-License-Identifier: GPL-3.0-only
#include "gateway.hpp"
#include "diagnostics.hpp"
#include "chat.hpp"
#include "voice/controller.hpp"
#ifdef XC_SOUP
#undef signals
#include <libsoup/soup.h>

// One bot Gateway socket handles the timeline and guild voice signalling.
namespace {
QByteArray resumeAddress(const QString &url){
    // Reconstruct the URL from an allowlisted host only. Never send a
    // credential to an arbitrary endpoint supplied in a payload.
    static const QRegularExpression valid(
        R"(\Awss://(gateway(?:-[a-z0-9-]{1,55})?\.discord\.gg)(?::443)?/?\z)");
    const auto match=valid.match(url);
    if(!match.hasMatch())return {};
    return "wss://"+match.captured(1).toLatin1()+"/?v=10&encoding=json";
}
}
class Gateway final : public VoiceLink {
    VoiceController *voice;
    bool up=false, resuming=false;
    Chat *chat;
    bool acknowledged=false,identified=false;
    int reconnects=0;
    QByteArray resumeUrl;
    SoupSession *http=soup_session_new();
    SoupWebsocketConnection *socket=nullptr;
    GCancellable *opening=nullptr;
    QTimer retry,heartbeat,deadline;
    int generation=0,delay=6000,interval=0;
    bool sent=false,waiting=false;
    QString resume;
    QJsonValue seq=QJsonValue::Null;
    struct Attempt {
        QPointer<Gateway> gateway;
        int generation;
        SoupMessage *message;
        ~Attempt(){g_object_unref(message);}
    };
    static constexpr int limit=8*1024*1024;

    static void opened(GObject *source,GAsyncResult *result,gpointer context) {
        std::unique_ptr<Attempt> attempt(static_cast<Attempt*>(context));
        GError *error=nullptr;
        auto connection=soup_session_websocket_connect_finish(SOUP_SESSION(source),result,&error);
        if(error) g_error_free(error);
        auto self=attempt->gateway;
        if(!self || attempt->generation!=self->generation) {
            if(connection) g_object_unref(connection);
            return;
        }
        if(!connection) {
            const auto status=soup_message_get_status(attempt->message);
            diagnostics::response(diagnostics::Request::Gateway,status);
            self->lost(0,status==401 || status==403);
            return;
        }
        self->socket=connection;
        soup_websocket_connection_set_max_incoming_payload_size(connection,limit);
        g_signal_connect(connection,"message",G_CALLBACK(Gateway::receive),self.data());
        g_signal_connect(connection,"closed",G_CALLBACK(Gateway::closed),self.data());
    }
    static void closed(SoupWebsocketConnection *s,gpointer context) {
        auto self=static_cast<Gateway*>(context);
        if(s==self->socket) {
            const auto code=soup_websocket_connection_get_close_code(s);
            diagnostics::closed(code);
            self->lost(code);
        }
    }
    static void receive(SoupWebsocketConnection *s,gint type,GBytes *bytes,gpointer context) {
        auto self=static_cast<Gateway*>(context);
        if(s!=self->socket || type!=SOUP_WEBSOCKET_DATA_TEXT) return;
        gsize size=0;
        auto text=static_cast<const char*>(g_bytes_get_data(bytes,&size));
        if(size>limit) {self->lost(1009,true);return;}
        self->handle(QJsonDocument::fromJson(QByteArray::fromRawData(text,int(size))).object());
    }
    void start() {
        if(!chat->session->nativeVoiceAvailable() || !voice->isEnabled() ||
           chat->session->demo || chat->session->gatewayUrl.isEmpty() || opening || socket)return;
        const auto url=resumeUrl.isEmpty()?chat->session->gatewayUrl:resumeUrl;
        auto msg=soup_message_new("GET",url.constData());
        if(!msg) return;
        soup_message_set_flags(msg,SOUP_MESSAGE_NO_REDIRECT);
        diagnostics::event(diagnostics::Event::GatewayOpening);
        opening=g_cancellable_new();
        deadline.start(25000);
        soup_session_websocket_connect_async(http,msg,nullptr,nullptr,0,opening,opened,new Attempt{this,++generation,msg});
    }
    void send(int op,QJsonValue data) {
        if(!socket || soup_websocket_connection_get_state(socket)!=SOUP_WEBSOCKET_STATE_OPEN) return;
        auto json=QJsonDocument(Obj{{"op",op},{"d",data}}).toJson(QJsonDocument::Compact);
        soup_websocket_connection_send_text(socket,json.constData());
    }
    void beat() {
        if(waiting) {diagnostics::event(diagnostics::Event::GatewayMissed);lost();return;}
        send(1,seq);waiting=true;heartbeat.start(interval);
    }
    void handle(Obj event) {
        if(chat->session->authPaused())return;
        auto op=event["op"].toInt(-1);
        auto d=event["d"].toObject();
        if(op==10 && !sent) {
            diagnostics::event(diagnostics::Event::GatewayHello);
            interval=d["heartbeat_interval"].toInt();
            if(interval<1000 || interval>180000) {lost();return;}
            auto token=QString::fromLatin1(chat->session->verifiedBot());
            if(token.isEmpty()) {drop();return;}
            sent=true;heartbeat.start(QRandomGenerator::global()->bounded(interval));
            resuming= !resume.isEmpty() && seq.isDouble();
            if(resuming){
                diagnostics::event(diagnostics::Event::GatewayResuming);
                send(6,Obj{{"token",token},{"session_id",resume},{"seq",seq}});
            }else{
                if(identified){lost(0,true);return;}
                identified=true;
                diagnostics::event(diagnostics::Event::GatewayIdentify);
                const Obj props{{"os","linux"},{"browser","XisCord"},{"device","XisCord"}};
                send(2,Obj{{"token",token},{"intents",botGateway::intents(chat->session->messageContent)},{"properties",props}});
            }
        }else if(op==11){
            if(!acknowledged)diagnostics::event(diagnostics::Event::GatewayHeartbeat);
            acknowledged=true;waiting=false;
        }
        else if(op==1 && sent) {send(1,seq);waiting=true;}
        else if(op==7 || op==9 || op<0) {
            if(op<0) diagnostics::event(diagnostics::Event::GatewayBadFrame);
            const bool invalid=op==9 && !event["d"].toBool();
            if(invalid){
                diagnostics::event(diagnostics::Event::GatewayInvalidSession);
                seq=QJsonValue::Null;resume.clear();
            }
            lost(0,invalid || op<0);
        } else if(op==0 && sent) {
            auto kind=event["t"].toString();
            if(event["s"].isDouble()) seq=event["s"];
            if(kind=="RESUMED"){
                if(!resuming || up){lost(0,true);return;}
                diagnostics::event(diagnostics::Event::GatewayResumed);
                onlineShared();
                voice->dispatch("READY",{});
                return;
            }
            if(kind=="READY"){
                if(up || resuming){
                    diagnostics::event(diagnostics::Event::GatewayInvalidReady);
                    lost(0,true);return;
                }
                if(!chat->session->acceptVoiceReady(d)){
                    chat->session->pauseLogin(true);
                    lost(0,true);return;
                }
                diagnostics::event(diagnostics::Event::GatewayReady);
                resume=d["session_id"].toString();
                if(d.contains("resume_gateway_url")){
                    resumeUrl=resumeAddress(d.value("resume_gateway_url").toString());
                    if(resumeUrl.isEmpty())diagnostics::event(diagnostics::Event::GatewayBadResume);
                }
                onlineShared();
                voice->dispatch("READY",{});
                if(chat->session->onBotReady)
                    QTimer::singleShot(0,chat->session,std::move(chat->session->onBotReady));
                return;
            }
            if(!up && !resuming)return;
            if(kind=="GUILD_CREATE"){
                chat->gatewayEvent(kind,d);
                voice->snapshot(d,resuming);
            }
            if(!d.contains("guild_id") && kind.startsWith("MESSAGE_")){
                chat->directEvent(kind,d);
                return;
            }
            if(!validId(d.value("guild_id").toString()))return;
            if(chat->directChats.contains(d.value("channel_id").toString()) && kind.startsWith("MESSAGE_"))return;
            if(kind.startsWith("MESSAGE_") || kind=="CHANNEL_DELETE")chat->gatewayEvent(kind,d);
            if(kind=="VOICE_STATE_UPDATE" || (up && kind=="VOICE_SERVER_UPDATE") ||
               kind=="CHANNEL_DELETE" || kind=="CHANNEL_CREATE" || kind=="CHANNEL_UPDATE")
                voice->dispatch(kind,d,resuming);
        }
    }
    void onlineShared(){
        up=true;resuming=false;deadline.stop();delay=6000;reconnects=0;
        diagnostics::event(diagnostics::Event::ChatLive);
        chat->live=true;chat->background.stop();chat->activity.clear_queue();
        chat->paintCounts();chat->updateConnection();
        // Catch up across the gap between the initial REST snapshot and READY.
        chat->nudge();
    }
    void drop(bool recoverable=false) {
        ++generation;
        deadline.stop();heartbeat.stop();retry.stop();
        if(opening) {g_cancellable_cancel(opening);g_object_unref(opening);opening=nullptr;}
        if(socket) {
            g_signal_handlers_disconnect_by_data(socket,this);
            if(soup_websocket_connection_get_state(socket)==SOUP_WEBSOCKET_STATE_OPEN)
                // A normal close retires the session. Preserve replay
                // only during a recoverable interruption, never on sign-out.
                soup_websocket_connection_close(socket,recoverable?4000:1000,nullptr);
            g_object_unref(socket);socket=nullptr;
        }
        sent=waiting=resuming=acknowledged=false;
    }
    void lost(int code=0,bool rejected=false) {
        // At most two resume attempts. Never identify a second time after rejection.
        const bool invalid=code==4007 || code==4009 || code==4003 || code==4004 ||
                           (code>=4010 && code<=4015);
        const bool mayResume=!invalid && !resume.isEmpty() && seq.isDouble() && !rejected && reconnects<2;
        drop(mayResume);
        up=false;
        diagnostics::event(diagnostics::Event::GatewayDisconnected);
        chat->live=false;chat->paintCounts();chat->updateConnection();
        if(!chat->session->authPaused()){
            diagnostics::event(diagnostics::Event::ChatPolling);
            chat->schedule();
            chat->background.start(6000);
        }
        if(!mayResume){
            resume.clear();resumeUrl.clear();seq=QJsonValue::Null;
        }
        if(!mayResume && !rejected && !invalid && (code==0 || code==1001 || code==1006)){
            voice->rejectVoice("Gateway unavailable. Sign out and back in to try voice again.");
        }else if(voice->gatewayLost(code,!mayResume)){
            ++reconnects;
            diagnostics::event(diagnostics::Event::GatewayRetry);
            retry.start(delay+QRandomGenerator::global()->bounded(1500));
            delay=qMin(120000,delay*2);
            return;
        }
        diagnostics::event(diagnostics::Event::GatewayStopped);
    }
public:
    bool updateVoiceState(const Obj &data) override {
        if(!up || !socket || !chat->session->nativeVoiceAvailable() ||
           !validId(data.value("guild_id").toString()) ||
           (!data.value("channel_id").isNull() && !validId(data.value("channel_id").toString())) ||
           soup_websocket_connection_get_state(socket)!=SOUP_WEBSOCKET_STATE_OPEN)return false;
        send(4,data);
        return true;
    }
    Gateway(Chat *c,VoiceController *vc):VoiceLink(vc),voice(vc),chat(c){
        for(auto t:{&heartbeat,&retry,&deadline}) t->setSingleShot(true);
        connect(&heartbeat,&QTimer::timeout,this,&Gateway::beat);
        connect(&retry,&QTimer::timeout,this,&Gateway::start);
        connect(&deadline,&QTimer::timeout,this,[this]{
            diagnostics::event(diagnostics::Event::GatewayTimeout);
            lost();
        });
        start();
    }
    ~Gateway() override {drop();soup_session_abort(http);g_object_unref(http);}
};
VoiceLink *openVoiceLink(Chat *c,VoiceController *vc){
    if(!vc || c->session->demo || !c->session->nativeVoiceAvailable())return nullptr;
    return new Gateway(c,vc);
}
#else
VoiceLink *openVoiceLink(Chat *,VoiceController *){return nullptr;}
#endif
