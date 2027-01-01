// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef XC_SOUP
#pragma push_macro("signals")
#undef signals
#include <libsoup/soup.h>
#pragma pop_macro("signals")
#include <sys/socket.h>

// Only the UI test binary wraps the two network setup functions. Both ends
// use the real WebSocket framing and the Qt/GLib event loop over a Unix pair.
// No host lookup, listening port, TLS credentials or live account.
struct FixtureGateway {
    inline static FixtureGateway *active=nullptr;
    SoupWebsocketConnection *peer=nullptr;
    int identifies=0,opens=0,resumes=0,resumeSeq=-1;
    QByteArray host="gateway.discord.gg";
    bool calls=false;
    int intents=13953;
    QList<Obj> states;
    bool opened=false;
    FixtureGateway(){CHECK(!active);active=this;}
    ~FixtureGateway(){if(peer)g_object_unref(peer);active=nullptr;}
    void send(const Obj &packet){
        const auto text=QJsonDocument(packet).toJson(QJsonDocument::Compact);
        soup_websocket_connection_send_text(peer,text.constData());
    }
    static void receive(SoupWebsocketConnection *,int type,GBytes *bytes,gpointer){
        CHECK(type==SOUP_WEBSOCKET_DATA_TEXT);
        gsize size=0;
        const auto data=static_cast<const char*>(g_bytes_get_data(bytes,&size));
        const auto packet=QJsonDocument::fromJson(QByteArray::fromRawData(data,int(size))).object();
        const int op=packet.value("op").toInt(-1);
        if(op==1){active->send({{"op",11}});return;}
        const auto d=packet.value("d").toObject();
        if(op==4){
            CHECK(active->calls && active->identifies==1);
            CHECK(!d.contains("token") && !d.contains("session_id"));
            CHECK(d.size()==4 && validId(d.value("guild_id").toString()));
            CHECK(d.value("self_mute").isBool() && d.value("self_deaf").isBool());
            active->states.append(d);return;
        }
        if(op==6){
            CHECK(active->resumeSeq>=0 && active->identifies==1);
            CHECK(d.value("seq").toInt()==active->resumeSeq && d.value("session_id")=="private-session");
            CHECK(d.value("token")=="synthetic.test.credential");
            ++active->resumes;return;
        }
        CHECK(op==2 && ++active->identifies==1);
        CHECK(d.value("token")=="synthetic.test.credential");
        CHECK(d.value("properties").toObject().value("browser")=="XisCord");
        CHECK(!d.contains("capabilities") && d.value("intents").toInt()==active->intents);
        CHECK(d.value("intents").toInt() & (1<<7));
    }
    static void until(std::function<bool()> done){
        for(int i=0;i<200&&!done();++i)wait(5);
        CHECK(done());
    }
    void ready(const Obj &data){
        CHECK(peer);
        // Wait for the async open callback to install the client handlers
        // before making the first frame readable.
        until([this]{return opened;});
        send({{"op",10},{"d",Obj{{"heartbeat_interval",41000}}}});
        until([this]{return identifies==1;});
        send({{"op",0},{"t","READY"},{"s",1},{"d",data}});
    }
};

extern "C" void __wrap_soup_session_websocket_connect_async(SoupSession *session,SoupMessage *msg,
    const char *,char **,int,GCancellable *cancel,GAsyncReadyCallback callback,gpointer context){
    auto fixture=FixtureGateway::active;
    CHECK(fixture && !fixture->peer);
    ++fixture->opens;
    const auto uri=soup_message_get_uri(msg);
    CHECK(!std::strcmp(g_uri_get_scheme(uri),"wss")&&!std::strcmp(g_uri_get_host(uri),fixture->host.constData()));
    CHECK(!std::strcmp(g_uri_get_query(uri),"v=10&encoding=json"));
    CHECK(soup_message_get_flags(msg)&SOUP_MESSAGE_NO_REDIRECT);
    int pair[2];
    CHECK(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)==0);
    auto connection=[uri](int fd,SoupWebsocketConnectionType type){
        auto socket=g_socket_new_from_fd(fd,nullptr);
        CHECK(socket);
        auto stream=g_socket_connection_factory_create_connection(socket);
        auto ws=soup_websocket_connection_new(G_IO_STREAM(stream),uri,type,nullptr,nullptr,nullptr);
        g_object_unref(stream);g_object_unref(socket);
        CHECK(ws);
        return ws;
    };
    fixture->peer=connection(pair[0],SOUP_WEBSOCKET_CONNECTION_SERVER);
    g_signal_connect(fixture->peer,"message",G_CALLBACK(FixtureGateway::receive),nullptr);
    auto task=g_task_new(session,cancel,callback,context);
    g_task_return_pointer(task,connection(pair[1],SOUP_WEBSOCKET_CONNECTION_CLIENT),g_object_unref);
    g_object_unref(task);
}
extern "C" SoupWebsocketConnection *__wrap_soup_session_websocket_connect_finish(
    SoupSession *,GAsyncResult *result,GError **error){
    CHECK(FixtureGateway::active);
    FixtureGateway::active->opened=true;
    return static_cast<SoupWebsocketConnection*>(g_task_propagate_pointer(G_TASK(result),error));
}
#endif
