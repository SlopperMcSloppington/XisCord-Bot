// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "qt.hpp"

// Selected once at startup. The standalone binary must never migrate the
// installed app's login, settings, drafts, avatar cache or autostart entry.
inline QString profileName="xiscord";
inline QString temporaryProfile;
inline QString botStateDirectory() {
    QString state=qEnvironmentVariable("XDG_STATE_HOME");
    if(state.isEmpty() || !QDir::isAbsolutePath(state))state=QDir::homePath()+"/.local/state";
    return QDir::cleanPath(state+"/xiscord-bot");
}
// Only explicitly selected options survive closing the portable client.
// The general QSettings profile and caches remain isolated per launch.
inline QSettings botOptions() {
    return QSettings(botStateDirectory()+"/options.ini",QSettings::IniFormat);
}
inline int interfaceScale() {
    const int value=botOptions().value("uiScale",100).toInt();
    switch(value) {
    case 80:case 90:case 100:case 110:case 125:case 150:case 175:case 200:return value;
    default:return 100;
    }
}
inline void applyInterfaceScale() {
    const int value=interfaceScale();
    if(value!=100 && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR"))
        qputenv("QT_SCALE_FACTOR",QByteArray::number(value/100.0));
}
inline QString profileFolder(QStandardPaths::StandardLocation location) {
    if(!temporaryProfile.isEmpty())return temporaryProfile+"/"+QString::number(int(location));
    auto path=QStandardPaths::writableLocation(location);
    return path.isEmpty()?QString():path+"/"+profileName;
}
