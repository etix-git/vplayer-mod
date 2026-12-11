// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(decode-limits): see kit_compat.hpp. The only file that uses libjpeg (VLC's contrib, IJG 10,
// linked by the CMake block marked KIT-GAP(decode-limits)).
#include "kit_compat/jpeg_prepare.hpp"

#include "kit_compat/exif.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#if VPLAYER_HAVE_LIBJPEG
#include <csetjmp>
extern "C" {
#include <jpeglib.h>
}
#endif

namespace vplayer::compat {

namespace {

constexpr uint64_t kFullDecodeMaxPixels = 24'000'000;  // beyond: the kit's full-size decode is too heavy
constexpr size_t kHeadBytes = 256u << 10;               // where the EXIF segments are

std::string read_head(const std::string &path, size_t n) {
    std::ifstream f(path, std::ios::binary);
    std::string s(n, '\0');
    f.read(&s[0], static_cast<std::streamsize>(n));
    s.resize(static_cast<size_t>(std::max<std::streamsize>(0, f.gcount())));
    return s;
}

#if VPLAYER_HAVE_LIBJPEG

struct ErrorMgr {
    jpeg_error_mgr pub;
    jmp_buf jump;
    char message[JMSG_LENGTH_MAX];
};

void on_error(j_common_ptr c) {
    auto *e = reinterpret_cast<ErrorMgr *>(c->err);
    (*c->err->format_message)(c, e->message);
    std::longjmp(e->jump, 1);
}
void on_message(j_common_ptr) {}  // warnings (a corrupt tail...): not into stderr

// libjpeg's part, with nothing but plain locals between setjmp and longjmp. Decodes at the smallest
// scale (n/8) that still covers the fitted size, into `rgba` (opaque RGBA).
bool decode_scaled(FILE *file, const std::string *bytes, int box_w, int box_h, std::vector<uint8_t> &rgba,
                   std::vector<uint8_t> &row, int *out_w, int *out_h, int *src_w, int *src_h, std::string *error) {
    jpeg_decompress_struct cinfo;
    ErrorMgr err;
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = on_error;
    err.pub.output_message = on_message;
    err.message[0] = '\0';
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&cinfo);
        *error = err.message;
        return false;
    }
    jpeg_create_decompress(&cinfo);
    if (bytes != nullptr) {
        jpeg_mem_src(&cinfo, reinterpret_cast<const unsigned char *>(bytes->data()), bytes->size());
    } else {
        jpeg_stdio_src(&cinfo, file);
    }
    jpeg_read_header(&cinfo, TRUE);
    *src_w = static_cast<int>(cinfo.image_width);
    *src_h = static_cast<int>(cinfo.image_height);
    const bool cmyk = cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK;
    cinfo.out_color_space = cmyk ? JCS_CMYK : JCS_RGB;
    int fw = 0, fh = 0;
    wnk::image::fit_size(*src_w, *src_h, box_w, box_h, &fw, &fh);
    unsigned num = 8;
    for (unsigned n = 1; n <= 8; ++n) {
        const auto scaled = [n](int v) { return static_cast<int>((static_cast<uint64_t>(v) * n + 7) / 8); };
        if (scaled(*src_w) >= fw && scaled(*src_h) >= fh) {
            num = n;
            break;
        }
    }
    cinfo.scale_num = num;
    cinfo.scale_denom = 8;
    jpeg_start_decompress(&cinfo);
    const int w = static_cast<int>(cinfo.output_width), h = static_cast<int>(cinfo.output_height);
    const int comps = cinfo.output_components;
    if (w <= 0 || h <= 0 || static_cast<uint64_t>(w) * static_cast<uint64_t>(h) > 64ull << 20 ||
        (comps != 3 && comps != 4)) {
        jpeg_destroy_decompress(&cinfo);
        *error = "unexpected output";
        return false;
    }
    rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    row.resize(static_cast<size_t>(w) * static_cast<size_t>(comps));
    // Adobe's CMYK is stored inverted (as Photoshop writes it); others plainly.
    const bool inverted = cinfo.saw_Adobe_marker != 0;
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW r = row.data();
        const unsigned y = cinfo.output_scanline;
        if (jpeg_read_scanlines(&cinfo, &r, 1) != 1) break;
        uint8_t *dst = &rgba[static_cast<size_t>(y) * static_cast<size_t>(w) * 4];
        for (int x = 0; x < w; ++x) {
            const uint8_t *s = &row[static_cast<size_t>(x) * static_cast<size_t>(comps)];
            if (comps == 3) {
                dst[0] = s[0], dst[1] = s[1], dst[2] = s[2];
            } else {
                const int c = inverted ? s[0] : 255 - s[0], m = inverted ? s[1] : 255 - s[1];
                const int yy = inverted ? s[2] : 255 - s[2], k = inverted ? s[3] : 255 - s[3];
                dst[0] = static_cast<uint8_t>(c * k / 255);
                dst[1] = static_cast<uint8_t>(m * k / 255);
                dst[2] = static_cast<uint8_t>(yy * k / 255);
            }
            dst[3] = 255;
            dst += 4;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    *out_w = w;
    *out_h = h;
    return true;
}

#endif

}  // namespace

bool jpeg_needs_prepare(uint64_t file_size, int width, int height, int components, int orientation) {
    const wnk::image::DecodeLimits kit;
    const wnk::image::ImageServiceConfig service;
    if (orientation != 1 || width <= 0 || height <= 0 || components == 4) return true;
    if (file_size > std::min<uint64_t>(kit.max_encoded_bytes, service.max_download_bytes)) return true;
    const uint64_t pixels = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    return width > kit.max_dimension || height > kit.max_dimension || pixels > kit.max_pixels ||
           pixels > kFullDecodeMaxPixels;
}

PreparedImage prepare_jpeg(const std::string &path, const std::string *bytes, int max_w, int max_h) {
    PreparedImage r;
    const std::string head = bytes != nullptr ? bytes->substr(0, kHeadBytes) : read_head(path, kHeadBytes);
    const int orientation = jpeg_orientation(head);
    int box_w = max_w, box_h = max_h;
    if (orientation_swaps(orientation)) std::swap(box_w, box_h);
    auto img = std::make_shared<wnk::image::ImageRGBA>();
#if VPLAYER_HAVE_LIBJPEG
    FILE *f = nullptr;
    if (bytes == nullptr && (f = std::fopen(path.c_str(), "rb")) == nullptr) {
        r.error = "cannot be read";
        return r;
    }
    std::vector<uint8_t> row;
    int w = 0, h = 0;
    const bool ok = decode_scaled(f, bytes, box_w, box_h, img->pixels, row, &w, &h, &r.source_width,
                                  &r.source_height, &r.error);
    if (f != nullptr) std::fclose(f);
    if (!ok) {
        if (r.error.empty()) r.error = "unreadable JPEG";
        return r;
    }
    img->width = w;
    img->height = h;
    int fw = 0, fh = 0;
    wnk::image::fit_size(w, h, box_w, box_h, &fw, &fh);
    if (fw < w || fh < h) *img = wnk::image::downscale(*img, fw, fh);
#else
    // The host: the kit's decoder with limits raised (it fits the picture itself).
    std::string data;
    if (bytes == nullptr) {
        std::ifstream in(path, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    wnk::image::DecodeLimits limits;
    limits.max_encoded_bytes = 64u << 20;
    limits.max_dimension = 16384;
    limits.max_pixels = 16384ull * 16384ull;
    limits.animate = false;
    auto d = wnk::image::decode_image(bytes != nullptr ? *bytes : data, box_w, box_h, limits);
    if (!d.image) {
        r.error = d.detail.empty() ? "unreadable JPEG" : d.detail;
        return r;
    }
    *img = *d.image;
    r.source_width = img->width;  // the kit reports no source size: the fitted one
    r.source_height = img->height;
#endif
    apply_orientation(*img, orientation);
    r.image = std::move(img);
    return r;
}

}  // namespace vplayer::compat
