// SPDX-License-Identifier: GPL-3.0-only
#include "native/backend.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using namespace xc;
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
