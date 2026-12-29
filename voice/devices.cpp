// SPDX-License-Identifier: GPL-3.0-only
#include "voice/devices.hpp"
#include <QtCore/qtimer.h>
#include <pulse/pulseaudio.h>

QString AudioRoutes::route(bool input,const QString &selected) const {
    const auto &id=selected.isEmpty()?(input?source:sink):selected;
    for(const auto &item:input?sources:sinks)
        if(item.id==id)return id+QChar(0)+item.port;
    return {};
}
namespace {
QString name(const char *v) {return v?QString::fromUtf8(v).left(512):QString();}
class Watch final : public QObject {
    pa_threaded_mainloop *loop=nullptr;
    pa_context *context=nullptr;
    bool running=false,busy=false,again=false;
    int pending=0;
    AudioRoutes state;
    std::function<void(AudioRoutes)> changed;
    // Pulse calls these functions on its own thread. No GUI objects are
    // touched until the snapshot is delivered to this object's event loop.
    void finish() {
        if(--pending)return;
        busy=false;
        QMetaObject::invokeMethod(this,[this,result=state]{changed(result);},Qt::QueuedConnection);
        if(again)refresh();
    }
    static void source(pa_context*,const pa_source_info *s,int end,void *ptr) {
        auto self=static_cast<Watch*>(ptr);
        if(end){self->finish();return;}
        if(!s || s->monitor_of_sink!=PA_INVALID_INDEX || self->state.sources.size()>=128)return;
        const auto p=s->active_port;
        if(p && p->available==PA_PORT_AVAILABLE_NO)return;
        self->state.sources.append({name(s->name),name(s->description),p?name(p->name):QString()});
    }
    static void sink(pa_context*,const pa_sink_info *s,int end,void *ptr) {
        auto self=static_cast<Watch*>(ptr);
        if(end){self->finish();return;}
        if(!s || self->state.sinks.size()>=128)return;
        const auto p=s->active_port;
        if(p && p->available==PA_PORT_AVAILABLE_NO)return;
        self->state.sinks.append({name(s->name),name(s->description),p?name(p->name):QString()});
    }
    static void server(pa_context*,const pa_server_info *s,void *ptr) {
        auto self=static_cast<Watch*>(ptr);
        if(s){
            self->state.connected=true;
            self->state.source=name(s->default_source_name);
            self->state.sink=name(s->default_sink_name);
        }
        self->finish();
    }
    void refresh() {
        if(busy){again=true;return;}
        if(pa_context_get_state(context)!=PA_CONTEXT_READY)return;
        busy=true;again=false;state={};pending=3;
        for(auto op:{pa_context_get_server_info(context,server,this),
                     pa_context_get_source_info_list(context,source,this),
                     pa_context_get_sink_info_list(context,sink,this)}) {
            if(op)pa_operation_unref(op);else finish();
        }
    }
    static void subscription(pa_context*,pa_subscription_event_type_t,uint32_t,void *ptr) {
        static_cast<Watch*>(ptr)->refresh();
    }
    void disconnected() {
        QMetaObject::invokeMethod(this,[this]{
            changed({});
            QTimer::singleShot(3000,this,[this]{stop();start();});
        },Qt::QueuedConnection);
    }
    static void status(pa_context *c,void *ptr) {
        auto self=static_cast<Watch*>(ptr);
        switch(pa_context_get_state(c)){
        case PA_CONTEXT_READY:
            pa_context_set_subscribe_callback(c,subscription,self);
            if(auto op=pa_context_subscribe(c,pa_subscription_mask_t(PA_SUBSCRIPTION_MASK_SOURCE|
                PA_SUBSCRIPTION_MASK_SINK|PA_SUBSCRIPTION_MASK_SERVER),nullptr,nullptr))pa_operation_unref(op);
            self->refresh();
            break;
        case PA_CONTEXT_FAILED:
        case PA_CONTEXT_TERMINATED:self->disconnected();break;
        default:break;
        }
    }
    void start() {
        loop=pa_threaded_mainloop_new();
        if(!loop){disconnected();return;}
        context=pa_context_new(pa_threaded_mainloop_get_api(loop),"XisCord devices");
        if(!context){disconnected();return;}
        pa_context_set_state_callback(context,status,this);
        if(pa_context_connect(context,nullptr,PA_CONTEXT_NOAUTOSPAWN,nullptr)<0){
            if(pa_context_get_state(context)!=PA_CONTEXT_FAILED)disconnected();
            return;
        }
        running=pa_threaded_mainloop_start(loop)==0;
        if(!running)disconnected();
    }
    void stop(){
        if(running)pa_threaded_mainloop_stop(loop);
        if(context){
            pa_context_set_state_callback(context,nullptr,nullptr);
            pa_context_set_subscribe_callback(context,nullptr,nullptr);
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        if(loop)pa_threaded_mainloop_free(loop);
        context=nullptr;loop=nullptr;running=busy=again=false;
    }
public:
    Watch(QObject *owner,std::function<void(AudioRoutes)> callback)
        :QObject(owner),changed(std::move(callback)){start();}
    ~Watch() override {stop();}
};
}
QObject *watchAudio(QObject *owner,std::function<void(AudioRoutes)> changed) {
    return new Watch(owner,std::move(changed));
}
