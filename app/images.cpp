// SPDX-License-Identifier: GPL-3.0-or-later
#include "images.hpp"

#include "bounded_cache.hpp"
#include "kit_compat/kit_compat.hpp"

#include "wnk/image/image.hpp"

#include <cctype>
#include <cstdlib>
#include <set>

namespace vplayer {

namespace {

std::string lower_extension(const std::string &name) {
    const size_t dot = name.rfind('.');
    const size_t slash = name.rfind('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = name.substr(dot + 1);
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

uint32_t be16(const std::string &b, size_t at) {
    return static_cast<uint32_t>(static_cast<uint8_t>(b[at]) << 8 | static_cast<uint8_t>(b[at + 1]));
}
uint32_t be32(const std::string &b, size_t at) { return be16(b, at) << 16 | be16(b, at + 2); }
uint32_t le16(const std::string &b, size_t at) {
    return static_cast<uint32_t>(static_cast<uint8_t>(b[at]) | static_cast<uint8_t>(b[at + 1]) << 8);
}
uint32_t le24(const std::string &b, size_t at) { return le16(b, at) | static_cast<uint32_t>(static_cast<uint8_t>(b[at + 2])) << 16; }
uint32_t le32(const std::string &b, size_t at) { return le16(b, at) | le16(b, at + 2) << 16; }

// A JPEG's size and components from its frame header (SOF0..SOF15, not DHT, JPG or DAC).
void jpeg_frame(const std::string &b, ImageInfo *info) {
    size_t i = 2;
    while (i + 4 <= b.size()) {
        if (static_cast<uint8_t>(b[i]) != 0xFF) return;
        const uint8_t m = static_cast<uint8_t>(b[i + 1]);
        if (m == 0xFF) {
            ++i;
            continue;
        }
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD8)) {
            i += 2;
            continue;
        }
        if (m == 0xDA || m == 0xD9) return;
        const size_t len = be16(b, i + 2);
        if (len < 2) return;
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            if (i + 10 > b.size()) return;
            info->height = static_cast<int>(be16(b, i + 5));
            info->width = static_cast<int>(be16(b, i + 7));
            info->components = static_cast<uint8_t>(b[i + 9]);
            return;
        }
        i += 2 + len;
    }
}

}  // namespace

bool vlc_image(const std::string &name) {
    static const std::set<std::string> kVlc = {"tif", "tiff", "tga", "psd", "ppm", "pgm", "pbm", "pnm",
                                               "jp2", "j2k",  "qoi", "exr", "hdr", "dds", "pcx"};
    return kVlc.count(lower_extension(name)) != 0;
}

ImageInfo probe_image(const std::string &b) {
    ImageInfo info;
    info.format = wnk::image::sniff_format(b);
    const std::string &f = info.format;
    if (f == "jpeg") {
        jpeg_frame(b, &info);
    } else if (f == "png" && b.size() >= 24) {
        info.width = static_cast<int>(be32(b, 16));
        info.height = static_cast<int>(be32(b, 20));
    } else if (f == "gif" && b.size() >= 10) {
        info.width = static_cast<int>(le16(b, 6));
        info.height = static_cast<int>(le16(b, 8));
    } else if (f == "bmp" && b.size() >= 26) {
        info.width = static_cast<int>(le32(b, 18));
        info.height = std::abs(static_cast<int32_t>(le32(b, 22)));  // negative: top-down rows
    } else if (f == "webp" && b.size() >= 30) {
        const std::string chunk = b.substr(12, 4);
        if (chunk == "VP8 ") {
            info.width = static_cast<int>(le16(b, 26) & 0x3FFF);
            info.height = static_cast<int>(le16(b, 28) & 0x3FFF);
        } else if (chunk == "VP8L") {
            const auto u = [&b](size_t at) { return static_cast<uint32_t>(static_cast<uint8_t>(b[at])); };
            info.width = static_cast<int>(1 + (((u(22) & 0x3F) << 8) | u(21)));
            info.height = static_cast<int>(1 + (((u(24) & 0xF) << 10) | (u(23) << 2) | ((u(22) & 0xC0) >> 6)));
        } else if (chunk == "VP8X") {
            info.width = static_cast<int>(1 + le24(b, 24));
            info.height = static_cast<int>(1 + le24(b, 27));
        }
    }
    if (info.width < 0 || info.height < 0) info.width = info.height = 0;
    return info;
}

const char *route_name(ImageRoute r) {
    switch (r) {
        case ImageRoute::Direct: return "direct";
        case ImageRoute::PrepareJpeg: return "prepare JPEG";
        case ImageRoute::Copy: return "copy";
        case ImageRoute::Decode: return "decode";
        case ImageRoute::ViaVlc: return "libVLC";
        case ImageRoute::TooLarge: return "too large";
        case ImageRoute::Unsupported: return "unsupported";
    }
    return "?";
}

ImageRoute route_local(const std::string &name, uint64_t size, const std::string &head, ImageInfo *found) {
    const ImageInfo info = probe_image(head);
    if (found != nullptr) *found = info;
    if (info.format == "jpeg") {
        // KIT-GAP(decode-limits), KIT-GAP(exif): without them, a JPEG is always Direct.
        if (compat::jpeg_needs_prepare(size, info.width, info.height, info.components, compat::jpeg_orientation(head)))
            return ImageRoute::PrepareJpeg;
        return ImageRoute::Direct;
    }
    if (!info.format.empty()) {  // sniff_format knows only the kit's formats
        const uint64_t pixels = static_cast<uint64_t>(info.width) * static_cast<uint64_t>(info.height);
        if (pixels > kMaxPixels) return ImageRoute::TooLarge;
        const wnk::image::DecodeLimits kit;
        const wnk::image::ImageServiceConfig service;
        // Over the kit's limits: libVLC reads it instead (it decodes these formats too).
        if (size > kit.max_encoded_bytes || size > service.max_download_bytes || info.width > kit.max_dimension ||
            info.height > kit.max_dimension)
            return ImageRoute::ViaVlc;
        return ImageRoute::Direct;
    }
    return vlc_image(name) ? ImageRoute::ViaVlc : ImageRoute::Unsupported;
}

ImageRoute route_fetched(const std::string &name, const std::string &bytes, uint64_t copy_max, ImageInfo *found) {
    const ImageInfo info = probe_image(bytes);
    if (found != nullptr) *found = info;
    if (info.format == "jpeg") {
        // KIT-GAP(decode-limits), KIT-GAP(exif): without them, a JPEG goes as the other kit formats.
        if (compat::jpeg_needs_prepare(bytes.size(), info.width, info.height, info.components,
                                       compat::jpeg_orientation(bytes)))
            return ImageRoute::PrepareJpeg;
    }
    if (!info.format.empty()) {
        const uint64_t pixels = static_cast<uint64_t>(info.width) * static_cast<uint64_t>(info.height);
        if (pixels > kMaxPixels) return ImageRoute::TooLarge;
        if (bytes.size() <= copy_max) return ImageRoute::Copy;
        return ImageRoute::Decode;
    }
    return vlc_image(name) ? ImageRoute::ViaVlc : ImageRoute::Unsupported;
}

std::string still_name(const std::string &location, uint64_t size, int64_t modified_s) {
    return cache_name(location + "|" + std::to_string(size) + "|" + std::to_string(modified_s), "img");
}

}  // namespace vplayer
