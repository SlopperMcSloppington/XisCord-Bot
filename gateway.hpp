// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace botGateway {
constexpr int guilds=1, voiceStates=1<<7, messages=1<<9, reactions=1<<10, content=1<<15;
constexpr int intents(bool readContent){
    return guilds | voiceStates | messages | reactions | (readContent?content:0);
}
}
