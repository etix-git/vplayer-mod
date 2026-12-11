// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(exif): see kit_compat.hpp. The APP1 walk follows VLC's jpeg_ParseExifApp1
// (modules/codec/jpeg.c), itself after GdkPixbuf's get_orientation.
#include "kit_compat/exif.hpp"

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace vplayer::compat {

namespace {

uint16_t u16(const uint8_t *p, bool little) {
    return little ? static_cast<uint16_t>(p[0] | p[1] << 8) : static_cast<uint16_t>(p[0] << 8 | p[1]);
}
uint32_t u32(const uint8_t *p, bool little) {
    return little ? static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24)
                  : static_cast<uint32_t>(static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]);
}

// Orientation (tag 0x0112, one SHORT) in IFD0 of the TIFF structure inside an Exif APP1 segment.
int tiff_orientation(const uint8_t *p, size_t n) {
    if (n < 8) return 1;
    bool little;
    if (p[0] == 'I' && p[1] == 'I') {
        little = true;
    } else if (p[0] == 'M' && p[1] == 'M') {
        little = false;
    } else {
        return 1;
    }
    if (u16(p + 2, little) != 42) return 1;
    const uint32_t ifd = u32(p + 4, little);
    if (ifd < 8 || ifd > n - 2) return 1;
    const uint16_t count = u16(p + ifd, little);
    for (uint32_t k = 0; k < count; ++k) {
        const size_t at = ifd + 2 + static_cast<size_t>(k) * 12;
        if (at + 12 > n) break;
        if (u16(p + at, little) != 0x0112) continue;
        if (u16(p + at + 2, little) != 3 || u32(p + at + 4, little) != 1) return 1;  // SHORT, one value
        const uint16_t v = u16(p + at + 8, little);
        return v >= 1 && v <= 8 ? v : 1;
    }
    return 1;
}

}  // namespace

int jpeg_orientation(const std::string &head) {
    const auto *b = reinterpret_cast<const uint8_t *>(head.data());
    const size_t n = head.size();
    if (n < 4 || b[0] != 0xFF || b[1] != 0xD8) return 1;
    size_t i = 2;
    while (i + 4 <= n) {
        if (b[i] != 0xFF) return 1;
        const uint8_t marker = b[i + 1];
        if (marker == 0xFF) {  // fill byte
            ++i;
            continue;
        }
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) {  // no length
            i += 2;
            continue;
        }
        if (marker == 0xDA || marker == 0xD9) return 1;  // image data or the end: no EXIF before it
        const size_t len = static_cast<size_t>(b[i + 2]) << 8 | b[i + 3];
        if (len < 2) return 1;
        const size_t seg = i + 4, seg_len = len - 2;
        if (marker == 0xE1 && seg_len >= 14 && seg + seg_len <= n && std::memcmp(b + seg, "Exif\0\0", 6) == 0)
            return tiff_orientation(b + seg + 6, seg_len - 6);
        i += 2 + len;
    }
    return 1;
}

void apply_orientation(wnk::image::ImageRGBA &img, int o) {
    if (o < 2 || o > 8 || img.width <= 0 || img.height <= 0) return;
    const int w = img.width, h = img.height;
    const bool swap = orientation_swaps(o);
    const int dw = swap ? h : w, dh = swap ? w : h;
    std::vector<uint8_t> out(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4);
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x) {
            int sx = x, sy = y;  // the source pixel shown at (x, y)
            switch (o) {
                case 2: sx = w - 1 - x; break;
                case 3: sx = w - 1 - x, sy = h - 1 - y; break;
                case 4: sy = h - 1 - y; break;
                case 5: sx = y, sy = x; break;
                case 6: sx = y, sy = h - 1 - x; break;
                case 7: sx = w - 1 - y, sy = h - 1 - x; break;
                case 8: sx = w - 1 - y, sy = x; break;
                default: break;
            }
            std::memcpy(&out[(static_cast<size_t>(y) * dw + x) * 4], &img.pixels[(static_cast<size_t>(sy) * w + sx) * 4], 4);
        }
    }
    img.pixels = std::move(out);
    img.width = dw;
    img.height = dh;
    img.delays_ms.clear();
    img.more_frames.clear();  // a still
}

}  // namespace vplayer::compat
