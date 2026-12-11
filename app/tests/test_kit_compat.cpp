// SPDX-License-Identifier: GPL-3.0-or-later
// The kit_compat layer (kit_compat/kit_compat.hpp): what it adds, and a canary per gap. A canary checks
// that the kit (pinned by KIT_REF) still lacks the feature; on a kit that has it, it fails and names
// the part of kit_compat/ to delete.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "kit_compat/kit_compat.hpp"
#include "still_encode.hpp"

#include "wnk/image/image.hpp"
#include "wnk/platform/files.hpp"

#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace vplayer;
using wnk::platform::FileKind;

namespace {

// w × h, the left half red and the right half blue.
wnk::image::ImageRGBA halves(int w, int h) {
    wnk::image::ImageRGBA img;
    img.width = w;
    img.height = h;
    img.pixels.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t *p = &img.pixels[(static_cast<size_t>(y) * w + x) * 4];
            const bool left = x < w / 2;
            p[0] = left ? 255 : 0;
            p[1] = 0;
            p[2] = left ? 0 : 255;
            p[3] = 255;
        }
    return img;
}

// An APP1 "Exif" segment with IFD0 holding only Orientation, big-endian ("MM") or little-endian ("II").
std::string exif_app1(int orientation, bool big_endian) {
    std::string tiff;
    auto u16 = [&](uint16_t v) {
        if (big_endian) {
            tiff += static_cast<char>(v >> 8);
            tiff += static_cast<char>(v & 0xFF);
        } else {
            tiff += static_cast<char>(v & 0xFF);
            tiff += static_cast<char>(v >> 8);
        }
    };
    auto u32 = [&](uint32_t v) {
        if (big_endian) {
            u16(static_cast<uint16_t>(v >> 16));
            u16(static_cast<uint16_t>(v & 0xFFFF));
        } else {
            u16(static_cast<uint16_t>(v & 0xFFFF));
            u16(static_cast<uint16_t>(v >> 16));
        }
    };
    tiff += big_endian ? "MM" : "II";
    u16(42);
    u32(8);  // IFD0 right after the header
    u16(2);  // two entries: a tag the parser skips, then Orientation
    u16(0x010F);  // Make, ASCII, 4 bytes in place
    u16(2);
    u32(4);
    tiff += std::string("TV\0\0", 4);
    u16(0x0112);  // Orientation, SHORT, 1
    u16(3);
    u32(1);
    u16(static_cast<uint16_t>(orientation));
    u16(0);
    u32(0);  // no IFD1
    const std::string body = std::string("Exif\0\0", 6) + tiff;
    const size_t len = body.size() + 2;
    std::string seg = "\xFF\xE1";
    seg += static_cast<char>(len >> 8);
    seg += static_cast<char>(len & 0xFF);
    return seg + body;
}

// A JPEG of `img` with that EXIF orientation (none for 0), the APP1 after stb's APP0 as cameras write it.
std::string jpeg_with(const wnk::image::ImageRGBA &img, int orientation, bool big_endian = true) {
    std::string j = encode_jpeg(img, 95);
    if (j.size() < 4 || orientation == 0) return j;
    size_t at = 2;
    if (static_cast<uint8_t>(j[2]) == 0xFF && static_cast<uint8_t>(j[3]) == 0xE0)  // after the JFIF APP0
        at = 4 + (static_cast<size_t>(static_cast<uint8_t>(j[4])) << 8 | static_cast<uint8_t>(j[5]));
    return j.substr(0, at) + exif_app1(orientation, big_endian) + j.substr(at);
}

bool reddish(const wnk::image::ImageRGBA &img, int x, int y) {
    const uint8_t *p = &img.pixels[(static_cast<size_t>(y) * img.width + x) * 4];
    return p[0] > 180 && p[2] < 80;
}
bool bluish(const wnk::image::ImageRGBA &img, int x, int y) {
    const uint8_t *p = &img.pixels[(static_cast<size_t>(y) * img.width + x) * 4];
    return p[2] > 180 && p[0] < 80;
}

// 3 × 2, each pixel's red channel its letter: a b c / d e f.
wnk::image::ImageRGBA letters() {
    wnk::image::ImageRGBA img;
    img.width = 3;
    img.height = 2;
    const char *s = "abcdef";
    for (int i = 0; i < 6; ++i) img.pixels.insert(img.pixels.end(), {static_cast<uint8_t>(s[i]), 0, 0, 255});
    return img;
}
std::string rows(const wnk::image::ImageRGBA &img) {
    std::string out;
    for (int y = 0; y < img.height; ++y) {
        if (y > 0) out += '/';
        for (int x = 0; x < img.width; ++x) out += static_cast<char>(img.pixels[(static_cast<size_t>(y) * img.width + x) * 4]);
    }
    return out;
}

}  // namespace

// --- image-ext ---

TEST("image-ext: compat::file_kind adds the pictures libVLC reads") {
    for (const char *n : {"a.tif", "a.TIFF", "a.tga", "a.psd", "a.ppm", "a.pgm", "a.pbm", "a.pnm", "a.jp2", "a.j2k",
                          "a.qoi", "a.exr", "a.hdr", "a.dds", "a.pcx", "a.jfif", "a.jpe"})
        CHECK(compat::file_kind(n) == FileKind::Image);
    CHECK(compat::file_kind("a.jpg") == FileKind::Image);
    CHECK(compat::file_kind("a.mkv") == FileKind::Video);
    CHECK(compat::file_kind("a.txt") == FileKind::Other);
    CHECK(compat::file_kind("a.heic") == FileKind::Other);  // not read here (no libheif)
    wnk::platform::FileEntry e;
    e.name = "scan.tif";
    e.kind = FileKind::Other;
    compat::fix_kind(e);
    CHECK(e.kind == FileKind::Image);
    e.name = "folder.tif";
    e.kind = FileKind::Folder;
    compat::fix_kind(e);
    CHECK(e.kind == FileKind::Folder);  // a folder stays one
}

TEST("canary image-ext: the kit's file_kind does not know .tif (else delete kit_compat/image_kinds.*)") {
    CHECK(wnk::platform::file_kind("a.tif") == FileKind::Other);
}

// --- exif ---

TEST("exif: orientation from APP1, both byte orders") {
    const auto img = halves(32, 16);
    for (int o = 1; o <= 8; ++o) {
        CHECK_EQ(compat::jpeg_orientation(jpeg_with(img, o, true)), o);
        CHECK_EQ(compat::jpeg_orientation(jpeg_with(img, o, false)), o);
    }
    CHECK_EQ(compat::jpeg_orientation(jpeg_with(img, 0)), 1);  // none
    CHECK_EQ(compat::jpeg_orientation(jpeg_with(img, 9)), 1);  // out of range
    CHECK_EQ(compat::jpeg_orientation("not a jpeg"), 1);
    CHECK_EQ(compat::jpeg_orientation(""), 1);
    std::string cut = jpeg_with(img, 6);
    cut.resize(30);  // the APP1 cut short
    CHECK_EQ(compat::jpeg_orientation(cut), 1);
    CHECK(!compat::orientation_swaps(1) && !compat::orientation_swaps(4));
    CHECK(compat::orientation_swaps(5) && compat::orientation_swaps(8));
}

TEST("exif: apply_orientation moves every pixel") {
    const char *want[] = {"", "abc/def", "cba/fed", "fed/cba", "def/abc", "ad/be/cf", "da/eb/fc", "fc/eb/da", "cf/be/ad"};
    for (int o = 1; o <= 8; ++o) {
        auto img = letters();
        compat::apply_orientation(img, o);
        CHECK_EQ(rows(img), std::string(want[o]));
        CHECK_EQ(img.pixels.size(), size_t{24});
    }
    auto img = letters();
    img.delays_ms = {100, 100};
    img.more_frames.push_back(img.pixels);
    compat::apply_orientation(img, 6);
    CHECK(!img.animated());  // a turned picture is a still
}

TEST("canary exif: the kit's decoder ignores the orientation (else delete kit_compat/exif.*)") {
    const auto d = wnk::image::decode_image(jpeg_with(halves(32, 16), 6));
    REQUIRE(d.image != nullptr);
    CHECK_EQ(d.image->width, 32);
    CHECK_EQ(d.image->height, 16);
}

// --- decode-limits ---

TEST("decode-limits: which JPEGs are prepared here") {
    CHECK(!compat::jpeg_needs_prepare(3u << 20, 4000, 3000, 3, 1));  // a phone photo, upright
    CHECK(compat::jpeg_needs_prepare(3u << 20, 4000, 3000, 3, 6));   // on its side
    CHECK(compat::jpeg_needs_prepare(3u << 20, 4000, 3000, 4, 1));   // CMYK
    CHECK(compat::jpeg_needs_prepare(17u << 20, 4000, 3000, 3, 1));  // over 16 MiB
    CHECK(compat::jpeg_needs_prepare(3u << 20, 9000, 3000, 3, 1));   // a side over 8192
    CHECK(compat::jpeg_needs_prepare(3u << 20, 6000, 5000, 3, 1));   // 30 Mpx: too much at full size
    CHECK(compat::jpeg_needs_prepare(3u << 20, 0, 0, 3, 1));         // no frame header seen
}

TEST("decode-limits: prepare_jpeg turns it upright and fits it") {
    const std::string jpeg = jpeg_with(halves(32, 16), 6);
    auto p = compat::prepare_jpeg("", &jpeg, 1920, 1080);
    REQUIRE(p.image != nullptr);
    CHECK_EQ(p.image->width, 16);  // turned: 16 wide, 32 high, never enlarged
    CHECK_EQ(p.image->height, 32);
    CHECK(reddish(*p.image, 8, 2));   // the left (red) half is now on top
    CHECK(bluish(*p.image, 8, 29));
    // From a file, into a box the turned picture fits by its height.
    char path[] = "/tmp/vplayer-compat-XXXXXX";
    const int fd = mkstemp(path);
    REQUIRE(fd >= 0);
    ::close(fd);
    { std::ofstream(path, std::ios::binary) << jpeg; }
    p = compat::prepare_jpeg(path, nullptr, 8, 8);
    std::remove(path);
    REQUIRE(p.image != nullptr);
    CHECK_EQ(p.image->width, 4);
    CHECK_EQ(p.image->height, 8);
    // Not a JPEG at all.
    const std::string junk = "\xFF\xD8\xFF garbage";
    p = compat::prepare_jpeg("", &junk, 100, 100);
    CHECK(p.image == nullptr);
    CHECK(!p.error.empty());
    p = compat::prepare_jpeg("/nonexistent/x.jpg", nullptr, 100, 100);
    CHECK(p.image == nullptr);
}

TEST("canary decode-limits: the kit refuses a JPEG over 16 MiB (else delete kit_compat/jpeg_prepare.*)") {
    std::string big = encode_jpeg(halves(32, 16), 90);
    big.resize(17u << 20, '\0');
    const auto d = wnk::image::decode_image(big);
    CHECK(d.image == nullptr);
    CHECK(d.error == wnk::image::ImageError::TooLarge);
    CHECK_EQ(wnk::image::DecodeLimits{}.max_dimension, 8192);
}
