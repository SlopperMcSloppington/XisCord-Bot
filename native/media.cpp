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
int gif_frames(View data) {
    if (data.size() < 14 || data.size() > preview_limit ||
        (data.substr(0, 6) != "GIF87a" && data.substr(0, 6) != "GIF89a")) return 0;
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
        !skip(13 + palette(data[10]))) return 0;
    int frames = 0;
    while (!data.empty()) {
        if (data.front() == ';') return frames;
        if (data.front() == '!') {
            if (!skip(2)) return 0;
        } else if (data.front() == ',' && data.size() >= 10) {
            const int x = word(1), y = word(3), w = word(5), h = word(7);
            if (!w || !h || x + w > width || y + h > height || ++frames > 500 ||
                !skip(11 + palette(data[9]))) return 0;
        } else return 0;
        for (;;) {
            if (data.empty()) return 0;
            const size_t n = static_cast<unsigned char>(data.front());
            if (!skip(n + 1)) return 0;
            if (n == 0) break;
        }
    }
    return 0;
}
} // namespace xc
