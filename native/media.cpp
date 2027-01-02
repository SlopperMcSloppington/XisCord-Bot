// SPDX-License-Identifier: GPL-3.0-only
#include "backend.hpp"

namespace xc {
const char* still_format(View data) {
    if (data.size() > preview_limit) return nullptr;
    if (data.substr(0, 8) == "\x89PNG\r\n\x1a\n") {
        data.remove_prefix(8);
        while (data.size() >= 12) {
            auto tag = data.substr(4, 4);
            if (tag == "acTL") return nullptr;
            if (tag == "IDAT") return "png";
            uint32_t n = 0;
            for (unsigned char byte : data.substr(0, 4)) n = (n << 8) | byte;
            if (n > data.size() - 12) return nullptr;
            data.remove_prefix(n + 12);
        }
    } else if (data.substr(0, 3) == "\xff\xd8\xff") return "jpeg";
    else if (data.size() >= 21 && data.substr(0, 4) == "RIFF" && data.substr(8, 4) == "WEBP") {
        auto tag = data.substr(12, 4);
        if (tag == "VP8X" && (data[20] & 2)) return nullptr;
        if (tag == "VP8 " || tag == "VP8L" || tag == "VP8X") return "webp";
    }
    return nullptr;
}

// Validate every GIF descriptor before Qt expands even the first frame.
// The reader advances past a block only after checking its remaining length.
std::vector<int> gif_delays(View data) {
    if (data.size() < 14 || data.size() > preview_limit ||
        (data.substr(0, 6) != "GIF87a" && data.substr(0, 6) != "GIF89a")) return {};
    auto word = [&data](size_t i) {
        return static_cast<unsigned char>(data[i]) + (static_cast<unsigned char>(data[i+1]) << 8);
    };
    auto skip = [&data](size_t n) {
        if (data.size() < n) return false;
        data.remove_prefix(n);
        return true;
    };
    auto palette = [](unsigned char flags) { return flags & 128 ? 3 * (2 << (flags & 7)) : 0; };
    const int width = word(6), height = word(8);
    if (!width || !height || width > 4096 || height > 4096 || width * height > 2100000 ||
        !skip(13 + palette(data[10]))) return {};
    std::vector<int> delays;
    bool control = false, loop = false;
    int delay = 100;
    while (!data.empty()) {
        if (data.front() == ';') {
            if (control || data.size()!=1) return {};
            return delays;
        }
        if (data.front() == '!') {
            if (data.size()<3) return {};
            const auto tag = static_cast<unsigned char>(data[1]);
            data.remove_prefix(2);
            if (tag == 0xf9) {
                if (control || data.size()<6 || data[0]!=4 || data[5]!=0) return {};
                delay = std::clamp(word(2)*10,60,2000);
                control = true;
                data.remove_prefix(6);
                continue;
            }
            if (tag == 0xff) {
                if (data[0]!=11 || data.size()<12) return {};
                const auto app = data.substr(1,11);
                if (app=="NETSCAPE2.0" || app=="ANIMEXTS1.0") {
                    // All repeat counts (including 0/infinite) mean one pass locally.
                    if (loop || !delays.empty() || data.size()<17 ||
                        data[12]!=3 || data[13]!=1 || data[16]!=0) return {};
                    loop=true;
                    data.remove_prefix(17);
                    continue;
                }
            } else if (tag != 0xfe) return {};
        } else if (data.front() == ',' && data.size() >= 11) {
            const int x = word(1), y = word(3), w = word(5), h = word(7);
            // Disposal can copy a whole canvas even for tiny frame rectangles.
            if (!w || !h || x+w>width || y+h>height || delays.size()>=180 ||
                (delays.size()+1)*width*height>48000000 ||
                !skip(11+palette(data[9])) || data.empty() || !data[0]) return {};
            delays.push_back(delay);
            control=false;
            delay=100;
        } else return {};
        for (;;) {
            if (data.empty()) return {};
            const size_t n = static_cast<unsigned char>(data.front());
            if (!skip(n + 1)) return {};
            if (n == 0) break;
        }
    }
    return {};
}
} // namespace xc
