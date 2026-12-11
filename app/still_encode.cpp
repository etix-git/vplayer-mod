// SPDX-License-Identifier: GPL-3.0-or-later
#include "still_encode.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb/stb_image_write.h"

namespace vplayer {

std::string encode_jpeg(const wnk::image::ImageRGBA &image, int quality) {
    if (image.width <= 0 || image.height <= 0 ||
        image.pixels.size() < static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4)
        return {};
    std::string out;
    out.reserve(static_cast<size_t>(image.width) * static_cast<size_t>(image.height) / 4);
    const int ok = stbi_write_jpg_to_func(
        [](void *ctx, void *data, int size) { static_cast<std::string *>(ctx)->append(static_cast<const char *>(data), static_cast<size_t>(size)); },
        &out, image.width, image.height, 4, image.pixels.data(), quality);
    return ok != 0 ? out : std::string();
}

std::string encode_jpeg_within(const wnk::image::ImageRGBA &image, uint64_t max_bytes) {
    for (const int q : {90, 75}) {
        std::string jpeg = encode_jpeg(image, q);
        if (!jpeg.empty() && jpeg.size() <= max_bytes) return jpeg;
    }
    return {};
}

}  // namespace vplayer
