// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore/qobject.h>
#include <QtCore/qstring.h>
#include <QtCore/qvector.h>
#include <functional>

struct AudioPort {
    QString id, title, port;
    bool operator==(const AudioPort &b) const {
        return id==b.id && title==b.title && port==b.port;
    }
};
struct AudioRoutes {
    QVector<AudioPort> sources,sinks;
    QString source,sink;
    bool connected=false;
    QString route(bool input,const QString &selected) const;
};

// Watches the sound server only while a call or the device panel is open.
QObject *watchAudio(QObject *owner,std::function<void(AudioRoutes)> changed);
