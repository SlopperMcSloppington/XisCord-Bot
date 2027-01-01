// SPDX-License-Identifier: GPL-3.0-only
#include "backend.hpp"
#include <cmath>
#include <stdexcept>

namespace xc {
namespace {
bool take(View& path, View prefix) {
    if (path.substr(0, prefix.size()) != prefix) return false;
    path.remove_prefix(prefix.size());
    return true;
}
bool id_part(View& path) {
    const auto end = path.find('/');
    if (end == View::npos || !digits(path.substr(0, end))) return false;
    path.remove_prefix(end);
    return true;
}
bool reaction(View path) {
    if (!take(path, "/reactions/")) return false;
    const auto end = path.find('/');
    if (end == View::npos || path.substr(end) != "/@me" || !end) return false;
    const auto code = path.substr(0, end);
    const auto hex = [](char ch){ return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F'); };
    size_t count = 0;
    for (size_t i = 0; i < code.size(); ++i) {
        if (++count > 500) return false;
        char c = code[i];
        if (c == '%') {
            if (i + 2 >= code.size() || !hex(code[i+1]) || !hex(code[i+2])) return false;
            auto pair = code.substr(i+1, 2);
            if (pair == "2F" || pair == "5C" || pair == "00") return false;
            i += 2;
        } else if (!(c == '_' || c == '*' || (c >= 'a' && c <= 'z') ||
                     (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    }
    return true;
}
} // namespace

bool dm_recipient(View user, View self) {
    return digits(user) && user.front()!='0' && !less_id("18446744073709551615", user)
        && positive(self) && user!=number(self);
}

bool allowed_request(View path, View method) {
    if (path.size() > 1700) return false;
    const bool get = method == "GET";
    if (path == "/users/@me" || path == "/gateway/bot") return get;
    // Bots can open a single conversation. There is no inbox enumeration.
    if (path == "/users/@me/channels") return method == "POST";
    if (take(path, "/users/@me/guilds?limit=200"))
        return get && (path.empty() || (take(path,"&after=") && positive(path)));
    if (take(path, "/guilds/")) return get && id_part(path) && path == "/channels";
    if (!take(path, "/channels/") || !id_part(path)) return false;
    if (!take(path, "/messages")) return false;
    if (path.empty()) return get || method == "POST";
    if (take(path,"/pins")) {
        if (take(path,"/")) return (method=="PUT" || method=="DELETE") && positive(path);
        if (!get || !take(path,"?limit=50")) return false;
        if (path.empty()) return true;
        if (!take(path,"&before=") || path.size()<19 || path.size()>64) return false;
        while (!path.empty()) {
            if (take(path,"%3A") || take(path,"%2B")) continue;
            auto c=path.front();
            if (!(c>='0' && c<='9') && c!='-' && c!='T' && c!='Z' && c!='.') return false;
            path.remove_prefix(1);
        }
        return true;
    }
    if (take(path, "?limit=")) {
        if (!get) return false;
        if (path == "1" || path == "50") return true;
        if (take(path, "50&around=")) return positive(path);
        if (take(path, "50&after=") || take(path,"25&after=")) return digits(path);
        const auto pos = path.find('&');
        if (pos == View::npos) return false;
        const View limit = path.substr(0, pos);
        if (!digits(limit) || limit.front() == '0' || less_id("100", limit)) return false;
        path.remove_prefix(pos);
        return take(path, "&before=") && digits(path);
    }
    if (!take(path, "/")) return false;
    if (digits(path)) return get || method == "PATCH" || method == "DELETE";
    return (method == "PUT" || method == "DELETE") && id_part(path) && reaction(path);
}

std::string page_route(View channel, View cursor, bool older, int limit) {
    if (!digits(channel) || (!cursor.empty() && !digits(cursor)) ||
        limit < 1 || limit > 100 || (older && cursor.empty()) ||
        (!older && limit != page_size && limit != page_size/2)) throw std::invalid_argument("Invalid history request");
    std::string path = "/channels/" + std::string(channel) + "/messages?limit=" + std::to_string(limit);
    if (!cursor.empty()) {
        path += older ? "&before=" : "&after=";
        path += cursor;
    }
    return path;
}

Result response(int status, bool transport_ok, bool ready, bool has_json,
                double retry_after, bool unknown_message) {
    if (status == 429) {
        const int delay = retry_after > 0 && retry_after < 86400
                        ? static_cast<int>(std::ceil(retry_after)) : 60;
        return {"retry", "Rate limited. Try again in " + std::to_string(delay) + " s.", delay};
    }
    if (status == 401) return {"unauthorized", ready
        ? "Discord rejected this request (401)."
        : "Bot token rejected (401). Check the token on your app’s Bot page."};
    if (status == 403) return {"access", "Discord denied access (403). Check permissions or token scope."};
    if (status >= 300 && status < 400) return {"access", "Unexpected redirect blocked."};
    if (status == 404 && unknown_message) return {"missing", "This message no longer exists."};
    if (status >= 400) return {status < 500 && status != 408 ? "access" : "retry",
                               "Discord returned HTTP " + std::to_string(status) + "."};
    if (!transport_ok || status < 200) return {"retry", "Could not securely reach Discord. Check your connection."};
    if (status != 204 && !has_json) return {"retry", "Invalid response from Discord."};
    return {"ok", ""};
}

int retry_ms(int previous) {
    return 2 * std::clamp(previous, poll_ms, 30000);
}
} // namespace xc
