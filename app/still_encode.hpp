// SPDX-License-Identifier: GPL-3.0-or-later
// Pictures made for the viewer, as JPEG files for its cache (stb_image_write from the kit's third_party).
#pragma once

#include "wnk/image/image.hpp"

#include <cstdint>
#include <string>

namespace vplayer {

// `image` (alpha dropped) as a JPEG of that quality (1..100); empty on failure.
std::string encode_jpeg(const wnk::image::ImageRGBA &image, int quality);
// At quality 90, else 75 when that is over `max_bytes`; empty when neither fits.
std::string encode_jpeg_within(const wnk::image::ImageRGBA &image, uint64_t max_bytes);

}  // namespace vplayer
