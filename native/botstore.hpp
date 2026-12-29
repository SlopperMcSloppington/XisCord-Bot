// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore/qstring.h>
#include <QtCore/qvector.h>
#include <functional>

namespace botstore {
enum class Mode : char { Unknown='?', Passphrase='P', Keyring='K' };
enum class Action { Store, Load, Forget };
struct Error { QString message; };
struct Entry { QString id; Mode mode; };
// The keyring backend only handles a random key. No bot token crosses this interface.
using Keyring=std::function<QByteArray(Action,const QByteArray&,const QByteArray&)>;
QByteArray desktopKey(Action action,const QByteArray &slot,const QByteArray &key);
void wipe(QByteArray &bytes);
class Store {
    QString folder;
    Keyring keyring;
public:
    explicit Store(QString location={},Keyring service=desktopKey);
    QVector<Entry> entries() const;
    // A non-empty return from save/forget describes a leftover key after file removal.
    QString save(const QString &id,const QByteArray &raw,Mode mode,const QByteArray &pass) const;
    QByteArray unlock(const QString &id,Mode expected,const QByteArray &pass) const;
    QString forget(const QString &id) const;
};
}
