// SPDX-License-Identifier: GPL-3.0-only
#include "native/backend.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using namespace xc;
    assert(emoji_labels(U"before ❤️ ❤ after")==U"before :heart: :heart: after");
    assert(emoji_labels(U"🔥😂💀")==U":fire::joy::skull:");
    assert(emoji_labels(U"👩🏽‍💻 ok 👍🏿")==U":woman_technologist::skin-tone-4: ok :thumbsup::skin-tone-6:");
    assert(emoji_labels(U"🇬🇧 1️⃣ ❤️‍🔥")==U":flag_gb: :one: :heart_on_fire:");
    assert(emoji_labels(U"中文 é # 2026 * © ™ ❤\ufe0e")==U"中文 é # 2026 * © ™ ❤\ufe0e");
    assert(emoji_labels(U"hello ❤\u200dtest")==U"hello :heart:\u200dtest");
    std::puts("PASS  Unicode emoji names, combined emoji and surrounding text");
    const Id guilds="/users/@me/guilds?limit=200";
    assert(allowed_request(guilds,"GET"));
    assert(allowed_request(guilds+"&after=42","GET"));
    assert(allowed_request(guilds+"&after=10000000000000000000","GET"));
    for (auto suffix : {"&after=", "&after=0", "&after=42&other=1", "&after=-2",
                        "&after=100000000000000000000", "&before=123", "0"})
        assert(!allowed_request(guilds+suffix,"GET"));
    assert(!allowed_request(guilds+"&after=42","POST"));
    assert(!allowed_request("/users/@me/channels","GET"));
    assert(!allowed_request("/channels/20/call/ring","POST"));

    Activity activity;
    assert(activity.next("").server.empty());
    activity.listed("dm");
    assert(activity.next("").server.empty());
    activity.listed("10");activity.listed("11");activity.listed("10");
    for (int i=0;i<6;++i)assert(activity.next("").server==(i%2?"11":"10"));
    activity.observe("11","25","200",true);
    activity.observe("11","25","201",true);
    const auto pending=activity.next("");
    assert(pending.server=="11" && pending.channel=="25" && pending.target=="201");
    assert(activity.next("").server=="10");
    assert(activity.next("").server=="11");
    std::puts("PASS  Bot route validation, pagination and fallback scheduling");
}
