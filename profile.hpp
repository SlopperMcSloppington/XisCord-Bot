// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "qt.hpp"

// Selected once at startup. The standalone binary must never migrate the
// installed app's login, settings, drafts, avatar cache or autostart entry.
inline QString profileName="xiscord";
inline QString temporaryProfile;
inline QString profileFolder(QStandardPaths::StandardLocation location) {
    if(!temporaryProfile.isEmpty())return temporaryProfile+"/"+QString::number(int(location));
    auto path=QStandardPaths::writableLocation(location);
    return path.isEmpty()?QString():path+"/"+profileName;
}
