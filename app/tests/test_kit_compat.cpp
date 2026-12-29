// SPDX-License-Identifier: GPL-3.0-or-later
// The kit_compat layer (kit_compat/kit_compat.hpp): what it adds, and a canary per gap. A canary checks
// that the kit (pinned by KIT_REF) still lacks the feature; on a kit that has it, it fails and names
// the part of kit_compat/ to delete.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "kit_compat/cell_refresh.hpp"
#include "kit_compat/choice_measure.hpp"
#include "kit_compat/dialog_buttons.hpp"
#include "kit_compat/image_fade.hpp"
#include "kit_compat/key_filter.hpp"
#include "kit_compat/kit_compat.hpp"
#include "kit_compat/ui_private.hpp"
#include "player/fonted_subtitle_view.hpp"
#include "still_encode.hpp"

#include "wnk/image/image.hpp"
#include "wnk/input/input.hpp"
#include "wnk/platform/files.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"
#include "wnk/ui/widgets.hpp"

#include <SDL.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <utility>
#include <type_traits>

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

// --- the UI gaps: a Ui drawn into a recorder, with pictures that arrive when the test says ---

namespace {

namespace kui = wnk::ui;
using wnk::Rect;
using wnk::Size;

// Records the boxes filled and the pictures drawn (with their opacity), and counts the text measured;
// text is half its size wide.
class Recorder : public wnk::render::Renderer {
 public:
    struct Drawn {
        Rect rect;
        float alpha;
    };
    std::vector<Drawn> fills, images;
    struct Stroke {
        Rect rect;
        wnk::render::Color colour;
    };
    std::vector<Stroke> strokes;  // the focus ring
    std::vector<wnk::render::FontId> text_fonts;  // the font of each text drawn
    mutable int measured = 0;     // measure_text calls, draw_text's included

    bool filled(const Rect &r) const {
        return std::any_of(fills.begin(), fills.end(), [&r](const Drawn &d) { return d.rect == r; });
    }

    void set_logical_size(Size) override {}
    void begin_frame(int, int) override {
        fills.clear();
        images.clear();
        strokes.clear();
        text_fonts.clear();
    }
    const wnk::render::CanvasMapping &mapping() const override { return map_; }
    void clear(wnk::render::Color) override {}
    void push_clip(const Rect &) override {}
    void pop_clip() override {}
    void push_translate(float dx, float dy) override {
        stack_.push_back(at_);
        at_.x += dx;
        at_.y += dy;
    }
    void pop_translate() override {
        at_ = stack_.back();
        stack_.pop_back();
    }
    void fill_rect(const Rect &r, wnk::render::Color c, float) override { fills.push_back({shift(r), c.a}); }
    void stroke_rect(const Rect &r, wnk::render::Color c, float, float) override { strokes.push_back({shift(r), c}); }
    void draw_image(wnk::render::TextureId, const Rect &dst, wnk::render::Color tint, const Rect &) override {
        images.push_back({shift(dst), tint.a});
    }
    float draw_text(const wnk::render::TextStyle &s, wnk::Point, std::string_view t) override {
        text_fonts.push_back(s.font);
        return measure_text(s, t);
    }
    float measure_text(const wnk::render::TextStyle &s, std::string_view t) const override {
        ++measured;
        return static_cast<float>(t.size()) * s.size * 0.5f;
    }
    float line_height(const wnk::render::TextStyle &s) const override { return s.size * 1.25f; }
    float ascent(const wnk::render::TextStyle &s) const override { return s.size; }
    void end_frame() override {}
    wnk::render::TextureId create_texture(int, int, const uint8_t *) override { return 1; }
    bool destroy_texture(wnk::render::TextureId) override { return true; }
    wnk::render::FontId load_font(std::vector<uint8_t>, std::string *) override { return 1; }
    wnk::render::FontId load_font_file(const std::string &, std::string *) override { return 1; }
    wnk::render::RenderStats stats() const override { return {}; }
    wnk::render::GpuInfo gpu_info() const override { return {}; }

 private:
    Rect shift(Rect r) const { return {r.x + at_.x, r.y + at_.y, r.w, r.h}; }
    wnk::render::CanvasMapping map_;
    wnk::Point at_;
    std::vector<wnk::Point> stack_;
};

// Answers on the main thread later, as the kit's source does: when the test calls complete().
struct Pictures : kui::ImageSource {
    std::vector<std::pair<Ticket, std::function<void(Loaded)>>> pending;
    Ticket next = 1;
    Ticket load(const std::string &, int, int, std::function<void(Loaded)> done) override {
        pending.emplace_back(next, std::move(done));
        return next++;
    }
    void cancel(Ticket t) override {
        pending.erase(std::remove_if(pending.begin(), pending.end(), [t](const auto &p) { return p.first == t; }),
                      pending.end());
    }
    wnk::render::TextureId texture(const std::string &) override { return 7; }
    void complete(bool ok = true) {
        auto p = std::move(pending);
        pending.clear();
        for (auto &x : p) {
            Loaded l;
            l.ok = ok;
            l.key = "k";
            l.width = 320;
            l.height = 180;
            x.second(l);
        }
    }
};

struct Screen {
    Recorder r;
    kui::Ui ui{r, kui::Theme{}};
    Pictures pictures;
    Screen() { ui.set_image_source(&pictures); }
    void frame(float dt = 1.0f / 60) {
        ui.update(dt);
        r.begin_frame(1920, 1080);
        ui.draw();
    }
};

const Rect kThumb{0, 0, 316, 186};

}  // namespace

// --- image-fade ---

TEST("image-fade: FadeInImage draws nothing until loaded, then fades in over what it covers") {
    Screen s;
    auto &icon = s.ui.root().add<kui::View>();
    icon.set_size(64, 64).set_align(kui::Align::Start, kui::Align::Start);
    auto &img = s.ui.root().add<compat::FadeInImage>("file:///thumb.bmp", 0.15f);
    img.set_size(kThumb.w, kThumb.h).set_align(kui::Align::Start, kui::Align::Start);
    img.set_covers(&icon);
    s.frame();
    REQUIRE(s.pictures.pending.size() == 1);
    CHECK(s.r.images.empty());
    CHECK(!s.r.filled(kThumb));  // no grey placeholder
    CHECK_EQ(icon.opacity(), 1.0f);

    s.pictures.complete();
    s.frame(0.05f);  // a third of the fade
    REQUIRE(s.r.images.size() == 1);
    CHECK(s.r.images[0].rect == kThumb);
    CHECK(s.r.images[0].alpha > 0.25f && s.r.images[0].alpha < 0.45f);
    CHECK_EQ(icon.opacity(), 1.0f);  // still seen through it
    for (int i = 0; i < 3; ++i) s.frame(0.05f);
    CHECK_EQ(img.shown(), 1.0f);
    REQUIRE(s.r.images.size() == 1);
    CHECK_EQ(s.r.images[0].alpha, 1.0f);
    CHECK_EQ(icon.opacity(), 0.0f);  // covered: hidden

    // Another picture: the icon again until it is in, and for good if it fails.
    img.set_url("file:///other.bmp");
    s.frame();
    CHECK(s.r.images.empty());
    CHECK_EQ(icon.opacity(), 1.0f);
    s.pictures.complete(false);
    s.frame();
    CHECK(img.state() == kui::ImageView::State::Failed);
    CHECK(s.r.images.empty());
    CHECK(!s.r.filled(kThumb));
    CHECK_EQ(icon.opacity(), 1.0f);
}

TEST("canary image-fade: the kit's ImageView shows grey while loading, then the picture at once "
     "(else delete kit_compat/image_fade.*)") {
    Screen s;
    auto &img = s.ui.root().add<kui::ImageView>("file:///thumb.bmp");
    img.set_size(kThumb.w, kThumb.h).set_align(kui::Align::Start, kui::Align::Start);
    s.frame();
    REQUIRE(s.pictures.pending.size() == 1);  // even a memory hit answers on a later frame
    CHECK(s.r.images.empty());
    CHECK(s.r.filled(kThumb));  // the placeholder
    s.pictures.complete();
    s.frame();
    REQUIRE(s.r.images.size() == 1);
    CHECK_EQ(s.r.images[0].alpha, 1.0f);  // no fade
}

// --- cell-refresh ---

TEST("cell-refresh: for_each_live_cell visits the cells that exist, in order") {
    Screen s;
    auto &rail = s.ui.root().add<kui::CollectionView>(kui::Axis::Horizontal, 1, Size{200, 300}, 20);
    rail.set_width(kui::Dim::fixed(1000)).set_align(kui::Align::Start, kui::Align::Start);
    rail.set_items(50, [](kui::Ui &, size_t) { return std::make_unique<kui::View>(); });
    s.frame();
    s.frame();
    std::vector<size_t> seen;
    compat::for_each_live_cell(rail, [&](size_t i, kui::View &cell) {
        CHECK(&cell == rail.cell(i));
        seen.push_back(i);
    });
    CHECK_EQ(seen.size(), rail.live_count());
    CHECK(!seen.empty() && seen.size() < 50);  // the ones on screen, not all
    CHECK_EQ(seen.front(), size_t{0});
    CHECK(std::is_sorted(seen.begin(), seen.end()));
    rail.set_items(0, {});
    size_t none = 0;
    compat::for_each_live_cell(rail, [&none](size_t, kui::View &) { ++none; });
    CHECK_EQ(none, size_t{0});
}

TEST("canary cell-refresh: set_items() makes every live cell again (else delete kit_compat/cell_refresh.hpp)") {
    Screen s;
    auto &rail = s.ui.root().add<kui::CollectionView>(kui::Axis::Horizontal, 1, Size{200, 300}, 20);
    rail.set_width(kui::Dim::fixed(1000)).set_align(kui::Align::Start, kui::Align::Start);
    std::map<size_t, int> made;
    auto factory = [&made](kui::Ui &, size_t i) {
        ++made[i];
        return std::make_unique<kui::View>();
    };
    rail.set_items(50, factory);
    s.frame();
    std::vector<size_t> live;
    for (size_t i = 0; i < 50; ++i)
        if (rail.cell(i) != nullptr) live.push_back(i);
    REQUIRE(!live.empty());
    rail.set_items(50, factory);  // the same items
    s.frame();
    for (size_t i : live) CHECK_EQ(made[i], 2);
}

// --- focus-speed, live-theme ---

namespace {

// Two ringed views 600 apart; the focus moves from the left one to the right one. What is left of the
// ring's 600-unit jump after `frames` frames of 1/60 s.
float ring_left_after(Screen &s, int frames) {
    auto &row = s.ui.root().add<kui::Row>(400);
    row.set_align(kui::Align::Start, kui::Align::Start);
    auto &a = row.add<kui::View>();
    auto &b = row.add<kui::View>();
    for (kui::View *v : {&a, &b}) {
        v->set_size(200, 100);
        v->set_focusable(true);
        v->set_focus_ring(true, 10);
    }
    s.ui.focus(&a);
    for (int i = 0; i < 30; ++i) s.frame();
    s.ui.focus(&b);
    for (int i = 0; i < frames; ++i) s.frame();
    if (s.r.strokes.empty()) return -1;
    const Rect ring = s.r.strokes.back().rect;
    const float target = 600 - s.ui.theme().ring_gap;
    return std::fabs(target - ring.x);
}

template <typename U, typename = void>
struct HasSetTheme : std::false_type {};
template <typename U>
struct HasSetTheme<U, std::void_t<decltype(std::declval<U &>().set_theme(std::declval<kui::Theme>()))>> : std::true_type {};

}  // namespace

TEST("focus-speed: quicken_focus_ring brings the ring to the new view in about half the time") {
    Screen s;
    compat::quicken_focus_ring(s.ui);
    CHECK_EQ(compat::focus_ring_rate(s.ui), compat::kQuickRingRate);
    const float left = ring_left_after(s, 6);  // 0.1 s
    REQUIRE(left >= 0);
    CHECK(left < 600 * 0.1f);
}

TEST("canary focus-speed: the kit's ring takes about 0.2 s (else delete quicken_* in kit_compat/ui_private.*)") {
    Screen s;
    CHECK_EQ(compat::focus_ring_rate(s.ui), 22.0f);
    const float left = ring_left_after(s, 6);
    REQUIRE(left >= 0);
    CHECK(left > 600 * 0.25f);
}

TEST("live-theme: the ring is drawn in the colour put into live_theme") {
    Screen s;
    auto &v = s.ui.root().add<kui::View>();
    v.set_size(200, 100).set_align(kui::Align::Start, kui::Align::Start);
    v.set_focusable(true);
    v.set_focus_ring(true, 10);
    s.ui.focus(&v);
    for (int i = 0; i < 30; ++i) s.frame();
    compat::live_theme(s.ui).focus_ring = wnk::render::Color::hex(0xFFD60AFF);
    s.frame();
    REQUIRE(!s.r.strokes.empty());
    const auto c = s.r.strokes.back().colour;
    CHECK(c.r > 0.99f && c.g > 0.8f && c.g < 0.86f && c.b < 0.05f);
    CHECK_EQ(s.ui.theme().focus_ring.g, c.g);
}

// Settings → Subtitle font: the kit's SubtitleView draws plain text in the theme's bold; FontedSubtitleView
// swaps its own font in for its draw only (the Recorder loads every file as font 1).
TEST("live-theme: subtitles drawn in their own font, the theme's bold put back") {
    Screen s;
    compat::live_theme(s.ui).bold = 2;
    auto &v = s.ui.root().add<vplayer::FontedSubtitleView>();
    v.set_size(1920, 1080).set_align(kui::Align::Start, kui::Align::Start);
    auto cue = std::make_shared<wnk::media::SubtitleCue>();
    cue->text = "Hello";
    v.set_provider([cue] { return wnk::media::SubtitleView::Cues{cue}; });
    s.frame();
    REQUIRE(!s.r.text_fonts.empty());
    CHECK(std::all_of(s.r.text_fonts.begin(), s.r.text_fonts.end(), [](wnk::render::FontId f) { return f == 2; }));
    CHECK(v.set_font_file(s.ui, "/fonts/Subtitles.ttf"));
    s.frame();
    REQUIRE(!s.r.text_fonts.empty());
    CHECK(std::all_of(s.r.text_fonts.begin(), s.r.text_fonts.end(), [](wnk::render::FontId f) { return f == 1; }));
    CHECK_EQ(s.ui.theme().bold, wnk::render::FontId{2});
    CHECK(v.set_font_file(s.ui, ""));  // the theme's bold again
    s.frame();
    REQUIRE(!s.r.text_fonts.empty());
    CHECK_EQ(s.r.text_fonts.back(), wnk::render::FontId{2});
}

TEST("canary live-theme: the kit's Ui has no theme setter (else delete live_theme in kit_compat/ui_private.*)") {
    CHECK(!HasSetTheme<kui::Ui>::value);
    CHECK(std::is_const_v<std::remove_reference_t<decltype(std::declval<kui::Ui &>().theme())>>);
}

// --- choice-measure, dialog-buttons ---

namespace {

// The text measured in one frame with a Choice of 40 options on the screen.
template <typename C>
int measured_per_frame() {
    Screen s;
    s.ui.root().add<C>("Language", std::vector<std::string>(40, "an option"), 0).set_size(800, 80).set_align(
        kui::Align::Start, kui::Align::Start);
    s.frame();
    const int before = s.r.measured;
    s.frame();
    return s.r.measured - before;
}

// A dialog with five buttons of 20 characters (about 340 wide each here, 1800 in a row) in the kit's
// panel (920 wide), shown after `prepare` and laid out.
struct WideButtons {
    Screen s;
    std::vector<kui::Button *> buttons;
    kui::View *panel = nullptr;
    explicit WideButtons(const std::function<void(kui::Ui &, kui::Dialog &)> &prepare = {}) {
        auto d = std::make_unique<kui::Dialog>("Title");
        for (int i = 0; i < 5; ++i) buttons.push_back(&d->add_button(std::string(20, 'x')));
        panel = d->body().parent();
        if (prepare) prepare(s.ui, *d);
        s.ui.show_dialog(std::move(d));
        for (int i = 0; i < 30; ++i) s.frame();
    }
    bool one_row() const {
        return std::all_of(buttons.begin(), buttons.end(),
                           [this](const kui::Button *b) { return b->frame().y == buttons.front()->frame().y; });
    }
    bool inside() const {
        const Rect p = panel->frame();
        return std::all_of(buttons.begin(), buttons.end(), [&p](const kui::Button *b) {
            return b->frame().x >= p.x - 0.5f && b->frame().right() <= p.right() + 0.5f;
        });
    }
};

}  // namespace

TEST("choice-measure: CachedChoice measures its options once, not each frame") {
    CHECK(measured_per_frame<compat::CachedChoice>() < 40);
}

TEST("canary choice-measure: the kit's Choice measures every option each frame (else delete kit_compat/choice_measure.hpp)") {
    CHECK(measured_per_frame<kui::Choice>() >= 40);
}

TEST("dialog-buttons: fit_dialog_buttons puts buttons too wide for one row in rows inside the panel") {
    WideButtons w([](kui::Ui &ui, kui::Dialog &d) { compat::fit_dialog_buttons(ui, d); });
    CHECK(!w.one_row());
    CHECK(w.inside());
}

TEST("canary dialog-buttons: the kit's Dialog runs a wide row of buttons off its panel (else delete kit_compat/dialog_buttons.*)") {
    WideButtons w;
    CHECK(w.one_row());
    CHECK(!w.inside());
}

namespace {

using wnk::input::KeyEvent;
using Verdict = compat::RepeatFilter::Verdict;

KeyEvent key(int scancode, bool down, bool repeat, uint32_t ms) {
    KeyEvent e;
    e.scancode = scancode;
    e.keycode = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode));
    e.down = down;
    e.repeat = repeat;
    e.time_ms = ms;
    return e;
}

void push_key_up(int scancode) {
    SDL_Event ev{};
    ev.type = SDL_KEYUP;
    ev.key.state = SDL_RELEASED;
    ev.key.keysym.scancode = static_cast<SDL_Scancode>(scancode);
    SDL_PushEvent(&ev);
}

}  // namespace

TEST("late-release: a repeat whose key-up waits is dropped, the next press is taken (the TV's log)") {
    compat::RepeatFilter f;
    // 15935 Down repeat=1 with its key-up queued, 15936 Confirm: one move down, then OK.
    f.new_frame();
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, false, 15400), false) == Verdict::Take);
    f.new_frame();
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, true, 15935), true) == Verdict::Released);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, false, false, 15935), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_RETURN, true, false, 15936), false) == Verdict::Take);
    // 9045 Up repeat=1, 9046 Up: the press after the dropped repeat is a move of its own.
    f.new_frame();
    CHECK(f.check(key(SDL_SCANCODE_UP, true, true, 9045), true) == Verdict::Released);
    CHECK(f.check(key(SDL_SCANCODE_UP, false, false, 9045), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_UP, true, false, 9046), false) == Verdict::Take);
}

TEST("late-release: a held key repeats once a frame; presses and key-ups always pass") {
    compat::RepeatFilter f;
    f.new_frame();
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, false, 0), false) == Verdict::Take);
    for (uint32_t i = 0; i < 10; ++i) {
        f.new_frame();
        CHECK(f.check(key(SDL_SCANCODE_DOWN, true, true, 500 + 50 * i), false) == Verdict::Take);
    }
    f.new_frame();  // after a slow frame: three waited
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, true, 1000), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, true, 1050), false) == Verdict::Frame);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, true, 1100), false) == Verdict::Frame);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, false, false, 1120), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, false, 1130), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, false, false, 1140), false) == Verdict::Take);
    CHECK(f.check(key(SDL_SCANCODE_DOWN, true, false, 1150), false) == Verdict::Take);
}

TEST("late-release: release_queued finds that key's key-up and leaves it in the queue") {
    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS) == 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    CHECK(!compat::release_queued(SDL_SCANCODE_DOWN));
    push_key_up(SDL_SCANCODE_UP);
    CHECK(!compat::release_queued(SDL_SCANCODE_DOWN));
    push_key_up(SDL_SCANCODE_DOWN);
    CHECK(compat::release_queued(SDL_SCANCODE_DOWN));
    CHECK(compat::release_queued(SDL_SCANCODE_UP));
    SDL_Event ev;
    CHECK_EQ(SDL_PeepEvents(&ev, 1, SDL_PEEKEVENT, SDL_KEYUP, SDL_KEYUP), 1);
    int ups = 0;
    while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_KEYUP, SDL_KEYUP) == 1) ++ups;
    CHECK_EQ(ups, 2);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

TEST("canary late-release: the kit's mapper moves on a repeat before its key-up (else delete kit_compat/key_filter.*)") {
    wnk::input::ActionMapper m(wnk::input::default_keymap());
    const auto press = m.map(key(SDL_SCANCODE_DOWN, true, false, 0));
    REQUIRE(press.has_value());
    const auto repeat = m.map(key(SDL_SCANCODE_DOWN, true, true, 560));
    const auto up = m.map(key(SDL_SCANCODE_DOWN, false, false, 561));
    REQUIRE(repeat.has_value());
    CHECK(repeat->phase == wnk::input::Phase::Repeat);
    CHECK(repeat->action == press->action);
    REQUIRE(up.has_value());
    CHECK(up->phase == wnk::input::Phase::Release);
}
