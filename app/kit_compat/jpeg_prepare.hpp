// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(decode-limits) with KIT-GAP(exif): JPEGs the kit's image loader refuses, cannot read or
// would show on their side (kit_compat.hpp).
#pragma once

#include "wnk/image/image.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace vplayer::compat {

// Whether a JPEG has to be prepared here rather than handed to the kit as it is: an EXIF orientation
// other than 1, a CMYK or YCCK one (4 components), a size or dimensions over the kit's limits
// (image::DecodeLimits, ImageServiceConfig), more than 24 Mpx (the kit decodes at full size first:
// 96 MB and up), or a header that was not understood (`width` 0).
bool jpeg_needs_prepare(uint64_t file_size, int width, int height, int components, int orientation);

struct PreparedImage {
    std::shared_ptr<wnk::image::ImageRGBA> image;  // upright, fitted; null on failure
    int source_width = 0, source_height = 0;       // as stored
    std::string error;
};

// Decodes the JPEG at `path` (or in `*bytes` when given) fitted inside max_w × max_h once its EXIF
// orientation is applied, and upright. On the TV libjpeg decodes it already scaled down (1/8 to 1),
// so even a 200 Mpx photo needs about twice the screen's pixels; on the host, the kit's decoder with
// raised limits (tests, screenshots).
PreparedImage prepare_jpeg(const std::string &path, const std::string *bytes, int max_w, int max_h);

}  // namespace vplayer::compat
