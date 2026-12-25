// SPDX-License-Identifier: GPL-3.0-or-later
// Pictures (images.hpp): sizes from the first bytes, and which way each picture goes to the screen.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "images.hpp"
#include "still_encode.hpp"

#include <cstdint>
#include <string>

using namespace vplayer;

namespace {

void be16(std::string &s, uint32_t v) {
    s += static_cast<char>((v >> 8) & 0xFF);
    s += static_cast<char>(v & 0xFF);
}
void be32(std::string &s, uint32_t v) {
    be16(s, v >> 16);
    be16(s, v & 0xFFFF);
}
void le16(std::string &s, uint32_t v) {
    s += static_cast<char>(v & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
}
void le24(std::string &s, uint32_t v) {
    le16(s, v & 0xFFFF);
    s += static_cast<char>((v >> 16) & 0xFF);
}
void le32(std::string &s, uint32_t v) {
    le16(s, v & 0xFFFF);
    le16(s, v >> 16);
}

std::string png_head(uint32_t w, uint32_t h) {
    std::string s("\x89PNG\r\n\x1a\n", 8);
    be32(s, 13);
    s += "IHDR";
    be32(s, w);
    be32(s, h);
    s += std::string("\x08\x06\x00\x00\x00", 5);
    return s;
}

std::string gif_head(uint32_t w, uint32_t h) {
    std::string s = "GIF89a";
    le16(s, w);
    le16(s, h);
    s += std::string(4, '\0');
    return s;
}

std::string bmp_head(uint32_t w, int32_t h) {
    std::string s = "BM";
    s += std::string(16, '\0');
    le32(s, w);
    le32(s, static_cast<uint32_t>(h));
    s += std::string(8, '\0');
    return s;
}

std::string webp_vp8x(uint32_t w, uint32_t h) {
    std::string s = "RIFF";
    le32(s, 100);
    s += "WEBPVP8X";
    le32(s, 10);
    le32(s, 0);
    le24(s, w - 1);
    le24(s, h - 1);
    return s;
}

std::string webp_vp8l(uint32_t w, uint32_t h) {
    std::string s = "RIFF";
    le32(s, 100);
    s += "WEBPVP8L";
    le32(s, 10);
    s += '\x2F';
    const uint32_t bits = (w - 1) | (h - 1) << 14;
    le32(s, bits);
    s += std::string(8, '\0');
    return s;
}

// A JPEG's start: SOI and a baseline frame header (no image data).
std::string jpeg_head(uint32_t w, uint32_t h, int components = 3) {
    std::string s("\xFF\xD8", 2);
    s += std::string("\xFF\xE0", 2);  // an APP0 to step over
    be16(s, 16);
    s += std::string("JFIF\0\x01\x01\x00\x00\x01\x00\x01\x00\x00", 14);
    s += std::string("\xFF\xC0", 2);
    be16(s, static_cast<uint32_t>(8 + 3 * components));
    s += '\x08';
    be16(s, h);
    be16(s, w);
    s += static_cast<char>(components);
    for (int c = 0; c < components; ++c) s += std::string{static_cast<char>(c + 1), '\x11', '\x00'};
    return s;
}

wnk::image::ImageRGBA grey(int w, int h) {
    wnk::image::ImageRGBA img;
    img.width = w;
    img.height = h;
    img.pixels.assign(static_cast<size_t>(w) * h * 4, 128);
    return img;
}

}  // namespace

TEST("libVLC's formats") {
    CHECK(vlc_image("scan.tif") && vlc_image("SCAN.TIFF") && vlc_image("a.psd") && vlc_image("a.tga"));
    CHECK(vlc_image("a.jp2") && vlc_image("a.qoi") && vlc_image("a.exr") && vlc_image("a.dds") && vlc_image("a.pcx"));
    CHECK(!vlc_image("a.png") && !vlc_image("a.jpg") && !vlc_image("a.heic") && !vlc_image("a.avif"));
    CHECK(!vlc_image("dir.tif/file") && !vlc_image("tif"));
}

TEST("sizes from the first bytes") {
    auto i = probe_image(png_head(640, 480));
    CHECK_EQ(i.format, std::string("png"));
    CHECK(i.width == 640 && i.height == 480);
    i = probe_image(gif_head(320, 200));
    CHECK(i.format == "gif" && i.width == 320 && i.height == 200);
    i = probe_image(bmp_head(100, -50));  // top-down rows
    CHECK(i.format == "bmp" && i.width == 100 && i.height == 50);
    i = probe_image(webp_vp8x(5000, 3000));
    CHECK(i.format == "webp" && i.width == 5000 && i.height == 3000);
    i = probe_image(webp_vp8l(123, 456));
    CHECK(i.format == "webp" && i.width == 123 && i.height == 456);
    i = probe_image(jpeg_head(4000, 3000, 4));
    CHECK(i.format == "jpeg" && i.width == 4000 && i.height == 3000 && i.components == 4);
    const std::string real = encode_jpeg(grey(40, 30), 80);
    i = probe_image(real);
    CHECK(i.format == "jpeg" && i.width == 40 && i.height == 30 && i.components == 3);
    i = probe_image("<svg xmlns='http://www.w3.org/2000/svg'/>");
    CHECK(i.format == "svg" && i.width == 0);
    i = probe_image("II*\0 a TIFF");
    CHECK(i.format.empty());
    i = probe_image(std::string("\xFF\xD8\xFF", 3));  // cut short
    CHECK(i.format == "jpeg" && i.width == 0);
}

TEST("routes: files on a drive") {
    const uint64_t MiB = 1u << 20;
    CHECK(route_local("a.png", MiB, png_head(4000, 3000)) == ImageRoute::Direct);
    CHECK(route_local("a.png", 20 * MiB, png_head(4000, 3000)) == ImageRoute::ViaVlc);   // over 16 MiB
    CHECK(route_local("a.png", MiB, png_head(9000, 1000)) == ImageRoute::ViaVlc);        // a side over 8192
    CHECK(route_local("a.png", MiB, png_head(8000, 6000)) == ImageRoute::TooLarge);      // 48 Mpx
    CHECK(route_local("a.gif", MiB, gif_head(500, 500)) == ImageRoute::Direct);
    CHECK(route_local("a.svg", 4096, "<svg/>") == ImageRoute::Direct);
    CHECK(route_local("a.jpg", 3 * MiB, jpeg_head(4000, 3000)) == ImageRoute::Direct);   // upright, within limits
    CHECK(route_local("a.jpg", 17 * MiB, jpeg_head(4000, 3000)) == ImageRoute::PrepareJpeg);
    CHECK(route_local("a.jpg", 3 * MiB, jpeg_head(12000, 8000)) == ImageRoute::PrepareJpeg);  // scaled decode
    CHECK(route_local("a.jpg", 3 * MiB, jpeg_head(4000, 3000, 4)) == ImageRoute::PrepareJpeg);  // CMYK
    CHECK(route_local("a.jpg", 3 * MiB, std::string("\xFF\xD8\xFF", 3)) == ImageRoute::PrepareJpeg);  // no frame seen
    CHECK(route_local("scan.tif", 30 * MiB, "II*\0") == ImageRoute::ViaVlc);
    CHECK(route_local("a.psd", MiB, "8BPS") == ImageRoute::ViaVlc);
    CHECK(route_local("photo.heic", MiB, "....ftypheic") == ImageRoute::Unsupported);
    CHECK(route_local("notes.txt", 10, "hello") == ImageRoute::Unsupported);
    // The bytes decide, not the name: a PNG called .jpg is a PNG.
    CHECK(route_local("a.jpg", MiB, png_head(100, 100)) == ImageRoute::Direct);
}

TEST("routes: files read from a share") {
    const uint64_t MiB = 1u << 20;
    std::string png = png_head(800, 600) + std::string(1000, '\0');
    CHECK(route_fetched("a.png", png, 4 * MiB) == ImageRoute::Copy);
    CHECK(route_fetched("a.png", png, 100) == ImageRoute::Decode);  // larger than worth keeping as it is
    CHECK(route_fetched("a.png", png_head(8000, 6000), 4 * MiB) == ImageRoute::TooLarge);
    const std::string jpeg = encode_jpeg(grey(40, 30), 80);
    CHECK(route_fetched("a.jpg", jpeg, 4 * MiB) == ImageRoute::Copy);
    std::string big = jpeg_head(4000, 3000);
    big.resize(17 * MiB);
    CHECK(route_fetched("a.jpg", big, 4 * MiB) == ImageRoute::PrepareJpeg);
    CHECK(route_fetched("scan.tiff", "MM\0*", 4 * MiB) == ImageRoute::ViaVlc);
    CHECK(route_fetched("a.bin", "zzzz", 4 * MiB) == ImageRoute::Unsupported);
    for (auto r : {ImageRoute::Direct, ImageRoute::PrepareJpeg, ImageRoute::Copy, ImageRoute::Decode, ImageRoute::ViaVlc,
                   ImageRoute::TooLarge, ImageRoute::Unsupported})
        CHECK(std::string(route_name(r)) != "?");
}

TEST("cache names") {
    const std::string a = still_name("smb://nas/p/a.jpg", 100, 5);
    CHECK_EQ(a, still_name("smb://nas/p/a.jpg", 100, 5));
    CHECK(a != still_name("smb://nas/p/a.jpg", 101, 5));  // a changed file is made again
    CHECK(a != still_name("smb://nas/p/a.jpg", 100, 6));
    CHECK(a != still_name("smb://nas/p/b.jpg", 100, 5));
    CHECK_EQ(a.size(), size_t{20});
    CHECK(a.compare(16, 4, ".img") == 0);
}

TEST("encoding") {
    const auto img = grey(64, 48);
    const std::string j = encode_jpeg(img, 90);
    CHECK(j.size() > 100);
    CHECK(probe_image(j).width == 64);
    CHECK(!encode_jpeg_within(img, 1u << 20).empty());
    CHECK(encode_jpeg_within(img, 10).empty());  // fits at neither quality
    CHECK(encode_jpeg(wnk::image::ImageRGBA{}, 90).empty());
}
