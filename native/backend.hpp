// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace xc {
using View = std::string_view;
using Id = std::string;  // Exact decimal snowflakes, including 20-digit values.
constexpr int page_size = 50, max_rows = 150, poll_ms = 3000, revision_ms = 15000;
constexpr size_t preview_limit = 4 * 1024 * 1024;

inline bool digits(View s) {
    return !s.empty() && s.size() <= 20 &&
        std::all_of(s.begin(), s.end(), [](char c){ return c >= '0' && c <= '9'; });
}
inline View number(View s) {
    while (s.size() > 1 && s.front() == '0') s.remove_prefix(1);
    return s;
}
inline bool less_id(View a, View b) {
    a = number(a);
    b = number(b);
    return a.size() != b.size() ? a.size() < b.size() : a < b;
}
inline bool positive(View s) { return digits(s) && number(s) != "0"; }

std::u32string emoji_labels(std::u32string_view text);
bool allowed_request(View path, View method);
bool dm_recipient(View user, View self);
struct Result {
    const char* category;
    std::string message;
    int wait = 0;
};
Result response(int status, bool transport_ok, bool ready, bool has_json,
                double retry_after, bool unknown_message);
int retry_ms(int previous);
std::string page_route(View channel, View cursor, bool older, int limit);
const char* still_format(View bytes);
// A single finite pass. Delays (milliseconds) are sanitized before decoding.
std::vector<int> gif_delays(View bytes);

// Bound every session cache. A write refreshes the eviction order. Reads are
// side-effect free, so repeatedly painting a visible row cannot reorder checks.
template<typename Value>
class Recent {
    using Entries = std::list<std::pair<Id, Value>>;
    Entries entries;
    std::unordered_map<Id, typename Entries::iterator> index;
    size_t limit;
public:
    explicit Recent(size_t capacity) : limit(capacity) {}
    Recent(const Recent&) = delete;
    Recent& operator=(const Recent&) = delete;
    const Entries& items() const { return entries; }
    const Value* get(const Id& id) const {
        auto it = index.find(id);
        return it == index.end() ? nullptr : &it->second->second;
    }
    bool erase(const Id& id) {
        auto it = index.find(id);
        if (it == index.end()) return false;
        entries.erase(it->second);
        index.erase(it);
        return true;
    }
    void put(const Id& id, Value value) {
        auto it = index.find(id);
        if (it != index.end()) {
            it->second->second = std::move(value);
            entries.splice(entries.end(), entries, it->second);
            return;
        }
        entries.emplace_back(id, std::move(value));
        try {
            index.emplace(id, std::prev(entries.end()));
        } catch (...) {
            entries.pop_back();
            throw;
        }
        if (index.size() > limit) erase(entries.front().first);
    }
    void clear() { index.clear(); entries.clear(); }
};

struct Summary { Id server, last; bool retry = false; };
struct Count { Id server; uint64_t n; Id first; };
struct Check { Id server, channel, after, target; };

// The view owns the physical timers. This object decides whether a request
// may start, whether it needs a full page and when the next one is due.
struct Poll {
    enum Action { Wait, History, Incremental };
    bool busy = false, again = false, denied = false, full = false;
    int backoff = 0;
    bool can_revise() const { return !denied && !full && !backoff; }
    int schedule(int rate_delay) const {
        return denied || busy ? 0 : std::max({poll_ms, backoff, rate_delay});
    }
    Action begin() {
        if (busy || denied) return Wait;
        busy = true;
        return full ? History : Incremental;
    }
    int nudge(int remaining, int rate_delay) {
        if (busy) again = true;
        return !busy && can_revise() && !rate_delay && remaining > 150 ? 150 : 0;
    }
    bool complete() {
        const bool repeat = again;
        *this = {};
        return repeat;
    }
    bool failed(bool access_denied, bool history) {
        busy = false;
        denied = access_denied;
        full = history;
        if (denied) return false;
        backoff = retry_ms(backoff);
        return full || backoff >= 12000;
    }
};

class Activity {
    Recent<Id> latest{4096};
    Recent<Summary> known{4096};
    Recent<Summary> pending{4096};
    std::vector<Id> guilds;
    bool seen_dm = false;
    size_t turn = 0;
public:
    Poll poll;
    Recent<Count> unread{4096};
    void remember(const Id& channel, const Id& message);
    Id last(const Id& channel) const;
    Id server_of(const Id& channel) const;
    // nullptr means no unread change. An empty string means update the badge silently.
    const char* incoming(const Id& channel, const Id& message, const Id& server,
                         bool skip, bool mentioned, bool all);
    bool observe(const Id& server, const Id& channel, Id message, bool background);
    void defer_check(const Id& channel);
    void continue_check(const Id& channel);
    void listed(const Id& server);
    bool queued() const { return !pending.items().empty(); }
    void clear_queue() { pending.clear(); }
    Check next(const Id& active);
};
} // namespace xc
