// SPDX-License-Identifier: GPL-3.0-only
#include "backend.hpp"

namespace xc {
Id Activity::last(const Id& channel) const {
    const auto* value = latest.get(channel);
    return value ? *value : "0";
}

void Activity::remember(const Id& channel, const Id& message) {
    if (positive(channel) && positive(message) && less_id(last(channel), message))
        latest.put(channel, message);
}

Id Activity::server_of(const Id& channel) const {
    const auto* summary = known.get(channel);
    return summary ? summary->server : "";
}

const char* Activity::incoming(const Id& channel, const Id& message, const Id& server,
                               bool skip, bool mentioned, bool all) {
    if (!positive(channel) || !positive(message) || (server != "dm" && !positive(server)) ||
        !less_id(last(channel), message)) return nullptr;
    latest.put(channel, message);
    if (skip) return nullptr;
    const Count* old = unread.get(channel);
    unread.put(channel, {server, old ? old->n + 1 : 1, old ? old->first : message});
    if (server == "dm") return "New direct message";
    if (mentioned) return "You were mentioned";
    return all ? "New server message" : "";
}

bool Activity::observe(const Id& server, const Id& channel, Id message, bool background) {
    if (!positive(channel)) return false;
    if (!positive(message)) message = "0";
    auto* previous = known.get(channel);
    const bool new_dm = !previous && server == "dm" && seen_dm;
    // The first channel listing is a baseline, not a backlog of alerts.
    // DMs created after the first listing have no previous high-water mark.
    if (!previous && !new_dm && last(channel)=="0") remember(channel,message);
    const bool changed = previous && less_id(previous->last, message);
    const bool retry = previous && previous->retry && previous->server == server;
    const bool fetch = background && (changed || new_dm || (retry && previous->last == message))
                       && less_id(last(channel), message);
    if (fetch) pending.put(channel, {server, message});
    if (previous && !changed) message = previous->last;
    known.put(channel, {server, message, retry && !fetch && !changed});
    return fetch && new_dm;
}

void Activity::continue_check(const Id& channel) {
    auto prior=known.get(channel);
    if(prior && less_id(last(channel),prior->last)) pending.put(channel,*prior);
}
void Activity::defer_check(const Id& channel) {
    const auto* prior = known.get(channel);
    if (prior && less_id(last(channel), prior->last))
        known.put(channel, {prior->server, prior->last, true});
}

void Activity::listed(const Id& server) {
    if (server == "dm") seen_dm = true;
    else if (positive(server) && guilds.size() < 4096 &&
             std::find(guilds.begin(), guilds.end(), server) == guilds.end())
        guilds.push_back(server);
}

Check Activity::next(const Id& active) {
    while (queued()) {
        auto [channel, summary] = pending.items().front();
        pending.erase(channel);
        if (channel != active && less_id(last(channel), summary.last))
            return {summary.server, channel, last(channel), summary.last};
    }
    const auto current = turn++;
    if (current % 2 && !guilds.empty()) return {guilds[(current / 2) % guilds.size()], "", "", ""};
    return {"dm", "", "", ""};
}
} // namespace xc
