// SPDX-License-Identifier: GPL-3.0-only
#include "botstore.hpp"
#include <QtCore/qfile.h>
#include <QtCore/qlibrary.h>
#include <thread>
#include <condition_variable>
#include <mutex>
#undef signals
#include <libsecret/secret.h>

namespace botstore {
namespace {
constexpr auto unavailable="Desktop keyring unavailable. Unlock Secret Service or choose a passphrase.";
// Keep libsecret optional. A desktop without a keyring can still use passphrases.
struct Api {
    QLibrary library{"libsecret-1.so.0"};
    decltype(&secret_password_store_sync) store;
    decltype(&secret_password_lookup_sync) lookup;
    decltype(&secret_password_clear_sync) clear;
    decltype(&secret_password_free) release;
    Api(){
        library.setLoadHints(QLibrary::PreventUnloadHint);
        store=reinterpret_cast<decltype(store)>(library.resolve("secret_password_store_sync"));
        lookup=reinterpret_cast<decltype(lookup)>(library.resolve("secret_password_lookup_sync"));
        clear=reinterpret_cast<decltype(clear)>(library.resolve("secret_password_clear_sync"));
        release=reinterpret_cast<decltype(release)>(library.resolve("secret_password_free"));
    }
};
struct Timeout {
    GCancellable *cancel=g_cancellable_new();
    std::mutex mutex;
    std::condition_variable ready;
    bool done=false;
    std::thread timer;
    Timeout():timer([this]{
        std::unique_lock<std::mutex> guard(mutex);
        if(!ready.wait_for(guard,std::chrono::seconds(40),[this]{return done;}))g_cancellable_cancel(cancel);
    }){}
    ~Timeout(){
        {std::lock_guard<std::mutex> guard(mutex);done=true;}
        ready.notify_all();timer.join();g_object_unref(cancel);
    }
};
}
QByteArray desktopKey(Action action,const QByteArray &slot,const QByteArray &key){
    const auto runtime=qEnvironmentVariable("XDG_RUNTIME_DIR");
    if(qgetenv("DBUS_SESSION_BUS_ADDRESS").isEmpty() && (runtime.isEmpty() || !QFile::exists(runtime+"/bus")))
        throw Error{unavailable};
    static Api api;
    if(!api.store || !api.lookup || !api.clear || !api.release)throw Error{unavailable};
    static const SecretSchema schema=[]{
        SecretSchema s{};
        s.name="org.xiscord.Bot.TokenKey.v2";
        s.attributes[0]={"slot",SECRET_SCHEMA_ATTRIBUTE_STRING};
        return s;
    }();
    Timeout timeout;
    GError *error=nullptr;
    QByteArray result;
    bool ok=false;
    if(action==Action::Store){
        auto encoded=key.toBase64();
        const auto label="XisCord Bot "+slot.left(slot.indexOf('-'))+" ("+slot.right(8)+")";
        ok=api.store(&schema,SECRET_COLLECTION_DEFAULT,label.constData(),encoded.constData(),
                     timeout.cancel,&error,"slot",slot.constData(),nullptr);
        wipe(encoded);
    }else if(action==Action::Load){
        auto password=api.lookup(&schema,timeout.cancel,&error,"slot",slot.constData(),nullptr);
        if(password){
            QByteArray encoded(password);
            api.release(password);
            result=QByteArray::fromBase64(encoded,QByteArray::AbortOnBase64DecodingErrors);
            wipe(encoded);ok=result.size()==32;
        }
    }else ok=api.clear(&schema,timeout.cancel,&error,"slot",slot.constData(),nullptr);
    if(error){g_error_free(error);ok=false;}
    if(!ok){
        wipe(result);
        if(action==Action::Load)throw Error{"Key unavailable. Unlock your desktop keyring or paste a new bot token."};
        throw Error{unavailable};
    }
    return result;
}
}
