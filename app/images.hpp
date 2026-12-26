// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pictures: what a file is, and how the viewer gets it on the screen (pure parts, tested on the host).
//
// The kit's image loader reads PNG, JPEG, GIF, BMP, WebP and SVG from file:// and http(s) URLs.
// Everything else goes through libVLC: its access modules for shares (smb://, ftp://, sftp://,
// nfs://) and its avcodec decoders for formats the kit lacks (TIFF, PSD, Targa and more). Pictures
// made here go into a bounded cache folder (bounded_cache.hpp) and are shown from there.
#pragma once

#include "wnk/platform/files.hpp"

#include <cstdint>
#include <string>

namespace vplayer {

// Formats only libVLC decodes here (FFmpeg in its avcodec plugin): TIFF, Targa, PSD, PNM, JPEG 2000,
// QOI, OpenEXR, Radiance HDR, DDS, PCX.
bool vlc_image(const std::string &name);

struct ImageInfo {
    std::string format;   // "jpeg", "png", "gif", "bmp", "webp", "svg" (the kit's sniff_format), else ""
    int width = 0, height = 0;  // 0 when not found in the bytes given (an SVG has none)
    int components = 0;   // JPEG: 1 grey, 3 YCbCr, 4 CMYK/YCCK
};
// What the first bytes of a file say (a JPEG's frame header may come after large APP segments: give
// a few hundred KiB).
ImageInfo probe_image(const std::string &head);

enum class ImageRoute : uint8_t {
    Direct,       // the kit loads it as it is (file:// or the URL)
    PrepareJpeg,  // KIT-GAP(decode-limits)/KIT-GAP(exif): compat::prepare_jpeg, then the cache
    Copy,         // fetched bytes the kit reads: stored in the cache as they are (animations play)
    Decode,       // fetched bytes: the kit's decoder fits them to the screen, then the cache
    ViaVlc,       // libVLC decodes it (and reads it, for a share), then the cache
    TooLarge,     // a picture over kMaxPixels that only a full-size decoder could read
    Unsupported,
};
const char *route_name(ImageRoute r);

// Over this a picture that cannot be decoded at a reduced scale is refused: the kit and libVLC
// decode PNG, GIF, WebP and BMP at full size first (4 bytes a pixel).
constexpr uint64_t kMaxPixels = 40'000'000;

// A file on a drive: from its name, its size and its first bytes. `info`, when given: what
// probe_image found in them.
ImageRoute route_local(const std::string &name, uint64_t size, const std::string &head, ImageInfo *info = nullptr);
// A file read whole from a share (`bytes`): Copy when the kit reads it as it is and it is at most
// `copy_max` bytes.
ImageRoute route_fetched(const std::string &name, const std::string &bytes, uint64_t copy_max,
                         ImageInfo *info = nullptr);

// The cache name of a picture made from `location` (path or address) of that size and date.
std::string still_name(const std::string &location, uint64_t size, int64_t modified_s);

}  // namespace vplayer
