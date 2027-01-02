// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "qt.hpp"
#include <cstdio>

// All names below the private state root are relative to one pinned directory.
class BotState final {
    Q_DISABLE_COPY(BotState)
    int dir=-1,lock=-1;
    QMap<QString,QVariant> values;
    QSettings::Status error=QSettings::AccessError;
    bool load();
    bool writeOptions();
public:
    explicit BotState(const QString &path,bool create=true);
    ~BotState();
    bool valid() const {return dir>=0;}
    bool acquire();
    bool requireVoiceCodes(const QString &bot) const;
    bool setVoiceCodes(const QString &bot,bool required);
    FILE *newLog(QString &name);
    bool latestLog(QByteArray &tail) const;
    QVariant value(const QString &key,QVariant fallback={}) const {return values.value(key,fallback);}
    bool contains(const QString &key) const {return values.contains(key);}
    void setValue(const QString &key,const QVariant &value);
    void remove(const QString &key);
    QSettings::Status status() const {return error;}
};
constexpr int maxLogBytes=4*1024*1024;
