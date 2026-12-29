// SPDX-License-Identifier: GPL-3.0-or-later
// Text subtitles from libVLC's demuxers → kit cues (player/subtitle_text.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/subtitle_text.hpp"
#include "subtitle_encoding.hpp"

#include "wnk/media/ass_renderer.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace vplayer;
using wnk::media::kNoTime;
using wnk::media::SubtitleKind;

namespace {

constexpr uint32_t fourcc(const char (&s)[5]) {
    return static_cast<uint32_t>(static_cast<uint8_t>(s[0])) | static_cast<uint32_t>(static_cast<uint8_t>(s[1])) << 8 |
           static_cast<uint32_t>(static_cast<uint8_t>(s[2])) << 16 | static_cast<uint32_t>(static_cast<uint8_t>(s[3])) << 24;
}

std::shared_ptr<const wnk::media::SubtitleCue> cue(const char (&codec)[5], const std::string &data,
                                                   const char *encoding = nullptr, int64_t length = 2'000'000) {
    return text_subtitle_cue(fourcc(codec), reinterpret_cast<const uint8_t *>(data.data()), data.size(), encoding, 3,
                             10'000'000, length);
}

void box(std::string &out, const char *type, const std::string &body) {
    const uint32_t n = static_cast<uint32_t>(8 + body.size());
    out += static_cast<char>(n >> 24);
    out += static_cast<char>(n >> 16);
    out += static_cast<char>(n >> 8);
    out += static_cast<char>(n);
    out.append(type, 4);
    out += body;
}

}  // namespace

TEST("kinds") {
    CHECK(subtitle_kind(fourcc("subt")) == SubtitleKind::Text);
    CHECK(subtitle_kind(fourcc("ssa ")) == SubtitleKind::Text);
    CHECK(subtitle_kind(fourcc("tx3g")) == SubtitleKind::Text);
    CHECK(subtitle_kind(fourcc("wvtt")) == SubtitleKind::Text);
    CHECK(subtitle_kind(fourcc("bdpg")) == SubtitleKind::Bitmap);
    CHECK(subtitle_kind(fourcc("spu ")) == SubtitleKind::Bitmap);
    CHECK(subtitle_kind(fourcc("dvbs")) == SubtitleKind::Bitmap);
    CHECK(subtitle_kind(fourcc("ttxt")) == SubtitleKind::None);
}

TEST("subrip_tags_and_timing") {
    auto c = cue("subt", "<i>Hello</i> <font color=\"#ff0\">there</font>\r\n{\\an8}second line\n\n");
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Hello there\nsecond line"));
    CHECK_EQ(c->track, 3);
    CHECK_EQ(c->start_us, int64_t{10'000'000});
    CHECK_EQ(c->end_us, int64_t{12'000'000});
    CHECK_EQ(c->ass_events.size(), size_t{1});  // {\\an8}: also given to libass
}

TEST("subrip_placement_to_ass") {
    auto c = cue("subt", "{\\an8}<i>Top</i> and <font color=\"#FF8000\">orange</font>\nline");
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Top and orange\nline"));
    REQUIRE(c->ass_events.size() == 1);
    CHECK_EQ(c->ass_events[0], std::string("10000,0,Default,,0,0,0,,{\\an8}{\\i1}Top{\\i0} and {\\c&H0080FF&}orange{\\c}\\Nline"));
    // Every line goes to libass, in the viewer's look: tagged or not.
    const auto italic = cue("subt", "<i>italic</i>");
    REQUIRE(italic->ass_events.size() == 1);
    CHECK_EQ(italic->ass_events[0], std::string("10000,0,Default,,0,0,0,,{\\i1}italic{\\i0}"));
    const auto plain = cue("subt", "plain line");
    REQUIRE(plain->ass_events.size() == 1);
    CHECK_EQ(plain->ass_events[0], std::string("10000,0,Default,,0,0,0,,plain line"));
    CHECK(subtitle_ass_header().find("Style: Default,Inter") != std::string::npos);
    // The subtitles' own font: named by its full name, drawn as it is (not bold).
    const std::string own = subtitle_ass_header({}, 0, "Ubuntu Medium");
    CHECK(own.find("Style: Default,Ubuntu Medium,59,") != std::string::npos);
    CHECK(own.find(",&HFF000000,0,0,0,0,100,100,") != std::string::npos);
    CHECK(subtitle_ass_header().find(",&HFF000000,-1,0,0,0,100,100,") != std::string::npos);
}

// The look's colours as ASS "&HAABBGGRR" (alpha counts transparency).
TEST("look_colours") {
    SubtitleLook yellow;
    yellow.colour = 0xFFFF00;
    CHECK(subtitle_ass_header(yellow).find(",&H0000FFFF,") != std::string::npos);  // BGR
    CHECK(subtitle_ass_header().find(",&H00FFFFFF,") != std::string::npos);
    SubtitleLook faded;
    faded.transparency = 50;  // 128 of 255
    CHECK(subtitle_ass_header(faded).find(",&H80FFFFFF,") != std::string::npos);
    CHECK_EQ(subrip_ass_event("plain", true), std::string("0,0,Default,,0,0,0,,plain"));
    CHECK(subrip_ass_event("plain", false).empty());
}

// The whole style line: the default look (white, a normal black outline, no box, bottom centre 80 px
// up), and one with a box: BorderStyle 4, the box colour, padded by Shadow, the outline fading with
// the text.
TEST("look_style_line") {
    CHECK(subtitle_ass_header().find("Style: Default,Inter,59,&H00FFFFFF,&H000000FF,&H00000000,&HFF000000,"
                                     "-1,0,0,0,100,100,0,0,1,3,0,2,96,96,80,-1\n") != std::string::npos);
    SubtitleLook l;
    l.transparency = 50;
    l.outline_transparency = 50;  // 0.5 * 0.5: 75 % transparent, 191
    l.box_colour = 0x000080;      // navy
    l.box_transparency = 30;      // 77
    l.size = 2;                   // 76 px
    l.outline = 4;                // 0.11 * 76 = 8.4
    CHECK(subtitle_ass_header(l).find("Style: Default,Inter,76,&H80FFFFFF,&H000000FF,&HBF000000,&H4D800000,"
                                      "-1,0,0,0,100,100,0,0,4,8.4,19,2,96,96,80,-1\n") != std::string::npos);
    SubtitleLook none;
    none.outline = 0;
    CHECK(subtitle_ass_header(none).find(",0,0,1,0,0,2,") != std::string::npos);  // no outline at all
}

// The clock's style line: its colours and outline as the subtitles have them, at the size given, top
// left 100 px in, no box.
TEST("clock_style_line") {
    CHECK(clock_ass_header(ClockLook{}, 60).find("Style: Default,Inter,60,&H00FFFFFF,&H000000FF,&H00000000,&HFF000000,"
                                                 "-1,0,0,0,100,100,0,0,1,3,0,7,100,100,100,1\n") != std::string::npos);
    ClockLook c;
    c.colour = 0xFFFF00;          // yellow: BGR
    c.transparency = 50;
    c.outline_transparency = 50;  // 0.5 * 0.5: 75 % transparent, 191
    c.outline = 4;                // 0.11 * 60 = 6.6
    CHECK(clock_ass_header(c, 60).find("Style: Default,Inter,60,&H8000FFFF,&H000000FF,&HBF000000,&HFF000000,"
                                       "-1,0,0,0,100,100,0,0,1,6.6,0,7,100,100,100,1\n") != std::string::npos);
    ClockLook none;
    none.outline = 0;
    CHECK(clock_ass_header(none, 60).find(",0,0,1,0,0,7,") != std::string::npos);  // no outline at all
}

// Bottom and top centre, the middle of either side (wrapping in that half); the controls' room.
TEST("look_positions") {
    SubtitleLook l;
    CHECK(subtitle_ass_header(l).find(",2,96,96,80,-1\n") != std::string::npos);
    CHECK(subtitle_ass_header(l, 0.28f).find(",2,96,96,302,-1\n") != std::string::npos);  // above the bar
    l.position = SubtitleLook::Top;
    l.margin = 40;
    CHECK(subtitle_ass_header(l).find(",8,96,96,40,-1\n") != std::string::npos);
    CHECK(subtitle_ass_header(l, 0.14f).find(",8,96,96,151,-1\n") != std::string::npos);  // under the title line
    l.position = SubtitleLook::Left;
    CHECK(subtitle_ass_header(l, 0.28f).find(",4,40,1056,0,-1\n") != std::string::npos);
    l.position = SubtitleLook::Right;
    CHECK(subtitle_ass_header(l).find(",6,1056,40,0,-1\n") != std::string::npos);
}

// Plain text (teletext, captions, MP4 text, WebVTT) as an ASS event: braces escaped, a backslash that
// would be an escape kept as text, line breaks as \N.
TEST("plain_ass_event") {
    CHECK_EQ(plain_ass_event("a{b}c\\nd\\x\ne", 7),
             std::string("7,0,Default,,0,0,0,,a\\{b\\}c\\\u2060nd\\x\\Ne"));
    wnk::media::SubtitleCue t;
    t.start_us = 2'500'000;
    t.text = "Teletext";
    const auto styled = with_ass_event(std::make_shared<const wnk::media::SubtitleCue>(t));
    REQUIRE(styled->ass_events.size() == 1);
    CHECK_EQ(styled->ass_events[0], std::string("2500,0,Default,,0,0,0,,Teletext"));
    t.text.clear();
    CHECK(with_ass_event(std::make_shared<const wnk::media::SubtitleCue>(t))->ass_events.empty());  // clears
    CHECK_EQ(cue("tx3g", std::string("\0\x05Hello", 7))->ass_events.size(), size_t{1});
}

TEST("subrip_open_end_and_nul") {
    auto c = cue("subt", std::string("Line\0", 5), nullptr, 0);
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Line"));
    CHECK_EQ(c->end_us, kNoTime);
}

TEST("subrip_entities_and_ass_breaks") {
    auto c = cue("subt", "Tom &amp; Jerry\\NNext");
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Tom & Jerry\nNext"));
}

TEST("empty_payload_clears") {
    auto c = cue("subt", "");
    REQUIRE(c != nullptr);
    CHECK(c->empty());
}

TEST("windows_1252_fallback") {
    // "café – ok" in Windows-1252: é = E9, en dash = 96.
    auto c = cue("subt", "caf\xE9 \x96 ok");
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("caf\xC3\xA9 \xE2\x80\x93 ok"));
    // Valid UTF-8 stays as it is.
    CHECK_EQ(subtitle_utf8("caf\xC3\xA9", nullptr), std::string("caf\xC3\xA9"));
    // A truncated sequence is not UTF-8.
    CHECK_EQ(subtitle_utf8("a\xC3", nullptr), std::string("a\xC3\x83"));
}

TEST("chosen_encoding") {
    // "Привет" in Windows-1251 and in KOI8-R.
    const std::string cp1251 = "\xCF\xF0\xE8\xE2\xE5\xF2", koi8 = "\xF0\xD2\xC9\xD7\xC5\xD4";
    const std::string privet = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";
    CHECK_EQ(subtitle_utf8(cp1251, nullptr, "Windows-1251"), privet);
    CHECK_EQ(subtitle_utf8(koi8, nullptr, "KOI8-R"), privet);
    // A cue takes the viewer's encoding; UTF-8 text stays UTF-8 whatever is chosen.
    auto c = text_subtitle_cue(fourcc("subt"), reinterpret_cast<const uint8_t *>(cp1251.data()), cp1251.size(), nullptr,
                               1, 0, 1'000'000, "Windows-1251");
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, privet);
    CHECK_EQ(subtitle_utf8(privet, nullptr, "Windows-1251"), privet);
    // A declared encoding wins over the viewer's.
    CHECK_EQ(subtitle_utf8(koi8, "KOI8-R", "Windows-1251"), privet);
    // "Ελλάδα" (Windows-1253), "Łódź" (Windows-1250).
    CHECK_EQ(subtitle_utf8("\xC5\xEB\xEB\xDC\xE4\xE1", nullptr, "Windows-1253"),
             std::string("\xCE\x95\xCE\xBB\xCE\xBB\xCE\xAC\xCE\xB4\xCE\xB1"));
    CHECK_EQ(subtitle_utf8("\xA3\xF3\x64\x9F", nullptr, "Windows-1250"), std::string("\xC5\x81\xC3\xB3\x64\xC5\xBA"));
    // Through iconv: "中文" in GB18030, "日本" in Shift_JIS.
    CHECK_EQ(subtitle_utf8("\xD6\xD0\xCE\xC4", nullptr, "GB18030"), std::string("\xE4\xB8\xAD\xE6\x96\x87"));
    CHECK_EQ(subtitle_utf8("\x93\xFA\x96\x7B", nullptr, "Shift_JIS"), std::string("\xE6\x97\xA5\xE6\x9C\xAC"));
    // An encoding nobody knows: Windows-1252.
    CHECK_EQ(to_utf8("caf\xE9", "no-such-encoding"), std::string("caf\xC3\xA9"));
}

TEST("encoding_choices") {
    CHECK_EQ(std::string(subtitle_encodings()[0].name), std::string());
    CHECK_EQ(subtitle_encoding_index("windows-1251"), 5);
    CHECK_EQ(subtitle_encoding_index("nonsense"), 0);
    // Every choice converts (tables or iconv on this machine).
    for (const auto &e : subtitle_encodings()) {
        if (*e.name == 0) continue;
        CHECK_EQ(to_utf8("abc", e.name), std::string("abc"));
    }
    // Automatic: the subtitle language's code page, else the UI language's.
    CHECK_EQ(resolve_subtitle_encoding("", "ru", "en"), std::string("Windows-1251"));
    CHECK_EQ(resolve_subtitle_encoding("", "any", "uk"), std::string("Windows-1251"));
    CHECK_EQ(resolve_subtitle_encoding("", "", "sr"), std::string("Windows-1250"));
    CHECK_EQ(resolve_subtitle_encoding("", "", "de"), std::string("Windows-1252"));
    CHECK_EQ(resolve_subtitle_encoding("", "zh", "en"), std::string("GB18030"));
    CHECK_EQ(resolve_subtitle_encoding("KOI8-U", "ru", "en"), std::string("KOI8-U"));
}

TEST("ssa_event") {
    const std::string ev = "12,0,Default,,0,0,0,,{\\i1}Styled{\\i0} text\\Nline two";
    auto c = cue("ssa ", ev);
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Styled text\nline two"));
    REQUIRE(c->ass_events.size() == 1);
    CHECK_EQ(c->ass_events[0], ev);
}

TEST("tx3g") {
    std::string d;
    d += '\0';
    d += '\x05';
    d += "Hi\r\nU";
    d += std::string("\0\0\0\x0cstyl\0\0\0\0", 12);  // a style box after the text
    auto c = cue("tx3g", d);
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Hi\nU"));
    // Length past the end: malformed.
    CHECK(cue("tx3g", std::string("\0\x09" "abc", 5)) == nullptr);
    // UTF-16 with a byte order mark.
    std::string u = std::string("\0\x06\xFE\xFF\0H\0i", 8);
    auto c16 = cue("tx3g", u);
    REQUIRE(c16 != nullptr);
    CHECK_EQ(c16->text, std::string("Hi"));
}

TEST("webvtt_boxes") {
    std::string vttc, sample;
    box(vttc, "sttg", "line:0");
    box(vttc, "payl", "<v Bob>Hello</v> &amp; <i>bye</i>");
    box(sample, "vttc", vttc);
    auto c = cue("wvtt", sample);
    REQUIRE(c != nullptr);
    CHECK_EQ(c->text, std::string("Hello & bye"));

    std::string gap;
    box(gap, "vtte", "");
    auto e = cue("wvtt", gap);
    REQUIRE(e != nullptr);
    CHECK(e->empty());

    CHECK(cue("wvtt", std::string("\0\0\0\x40vttc", 8)) == nullptr);  // box larger than the sample
}

TEST("unknown_codec_and_time") {
    CHECK(cue("pgs ", "x") == nullptr);
    CHECK(text_subtitle_cue(fourcc("subt"), reinterpret_cast<const uint8_t *>("a"), 1, nullptr, 0, kNoTime, 0) == nullptr);
}

// A placed SubRip line through libass as on the TV: the header's style (size, position) applies.
TEST("subrip_placed_line_rendered") {
    if (!wnk::media::AssRenderer::available()) return;
    std::string err;
    auto r = wnk::media::AssRenderer::create(VPLAYER_TEST_FONT, &err);
    REQUIRE(r != nullptr);
    REQUIRE(r->set_track(subtitle_ass_header()));
    wnk::media::SubtitleCue cue;
    cue.start_us = 0;
    cue.end_us = 5'000'000;
    cue.ass_events.push_back(subrip_ass_event("{\\an8}Top line"));
    r->add_events(cue);
    std::vector<wnk::media::AssRenderer::Region> regions;
    bool changed = false;
    REQUIRE(r->render(1'000'000, 1920, 1080, 1920, 1080, &regions, &changed));
    REQUIRE(!regions.empty());
    int top = 1080, bottom = 0;
    for (const auto &g : regions) top = std::min(top, g.y), bottom = std::max(bottom, g.y + g.height);
    std::printf("placed line: y %d..%d\n", top, bottom);
    CHECK(bottom - top >= 40);  // the header's 59 px Inter, not libass's 18 px default
    CHECK(bottom < 300);        // at the top
}

// The header's style reaches the events (yellow here; libass's own default style is white): the
// [Events] Format line must be the standard one, which libass maps Matroska packets onto.
TEST("subrip_style_applies") {
    if (!wnk::media::AssRenderer::available()) return;
    std::string err;
    auto r = wnk::media::AssRenderer::create(VPLAYER_TEST_FONT, &err);
    REQUIRE(r != nullptr);
    SubtitleLook yellow_look;
    yellow_look.colour = 0xFFFF00;
    REQUIRE(r->set_track(subtitle_ass_header(yellow_look)));
    wnk::media::SubtitleCue cue;
    cue.start_us = 0;
    cue.end_us = 5'000'000;
    cue.ass_events.push_back(subrip_ass_event("{\\an8}HHHH"));
    r->add_events(cue);
    std::vector<wnk::media::AssRenderer::Region> regions;
    bool changed = false;
    REQUIRE(r->render(1'000'000, 1920, 1080, 1920, 1080, &regions, &changed));
    int yellow = 0, white = 0;
    for (const auto &g : regions)
        for (size_t i = 0; i + 3 < g.rgba.size(); i += 4) {
            if (g.rgba[i + 3] < 250) continue;
            if (g.rgba[i] > 200 && g.rgba[i + 1] > 200 && g.rgba[i + 2] < 80) ++yellow;
            if (g.rgba[i] > 200 && g.rgba[i + 1] > 200 && g.rgba[i + 2] > 200) ++white;
        }
    std::printf("yellow %d white %d\n", yellow, white);
    CHECK(yellow > white);
}

// Consecutive SubRip cues both reach libass (each its own ReadOrder: libass drops repeats).
TEST("subrip_consecutive_cues_rendered") {
    if (!wnk::media::AssRenderer::available()) return;
    std::string err;
    auto r = wnk::media::AssRenderer::create(VPLAYER_TEST_FONT, &err);
    REQUIRE(r != nullptr);
    REQUIRE(r->set_track(subtitle_ass_header()));
    const std::string a = "<i>first</i>", b = "{\\an8}second";
    const auto ca = text_subtitle_cue(fourcc("subt"), reinterpret_cast<const uint8_t *>(a.data()), a.size(), nullptr, 2,
                                      1'000'000, 4'000'000);
    const auto cb = text_subtitle_cue(fourcc("subt"), reinterpret_cast<const uint8_t *>(b.data()), b.size(), nullptr, 2,
                                      6'000'000, 6'000'000);
    REQUIRE(ca && cb);
    r->add_events(*ca);
    r->add_events(*cb);
    std::vector<wnk::media::AssRenderer::Region> regions;
    bool changed = false;
    REQUIRE(r->render(2'000'000, 1920, 1080, 1920, 1080, &regions, &changed));
    CHECK(!regions.empty());
    REQUIRE(r->render(8'000'000, 1920, 1080, 1920, 1080, &regions, &changed));
    CHECK(!regions.empty());
}

// A box (BorderStyle 4) as libass draws it: one rectangle in the box colour behind the line.
TEST("look_box_rendered") {
    if (!wnk::media::AssRenderer::available()) return;
    std::string err;
    auto r = wnk::media::AssRenderer::create(VPLAYER_TEST_FONT, &err);
    REQUIRE(r != nullptr);
    SubtitleLook l;
    l.box_colour = 0x0000FF;  // blue
    l.box_transparency = 0;
    REQUIRE(r->set_track(subtitle_ass_header(l)));
    wnk::media::SubtitleCue cue;
    cue.start_us = 0;
    cue.end_us = 5'000'000;
    cue.ass_events.push_back(plain_ass_event("Boxed line", 1));
    r->add_events(cue);
    std::vector<wnk::media::AssRenderer::Region> regions;
    bool changed = false;
    REQUIRE(r->render(1'000'000, 1920, 1080, 1920, 1080, &regions, &changed));
    int blue = 0, white = 0, top = 1080;
    for (const auto &g : regions) {
        top = std::min(top, g.y);
        for (size_t i = 0; i + 3 < g.rgba.size(); i += 4) {
            if (g.rgba[i + 3] < 250) continue;
            if (g.rgba[i] < 40 && g.rgba[i + 1] < 40 && g.rgba[i + 2] > 200) ++blue;
            if (g.rgba[i] > 200 && g.rgba[i + 1] > 200 && g.rgba[i + 2] > 200) ++white;
        }
    }
    std::printf("box: blue %d white %d, top %d\n", blue, white, top);
    CHECK(blue > white);  // the box is larger than the letters on it
    CHECK(white > 0);
    CHECK(top > 900);     // at the bottom
}

// The subtitles' own font as the player attaches it (its file, then the bundled fallbacks): libass
// finds a TrueType face by its full name (font_catalog's SubtitleFont::ass_name), not by its PostScript
// name, which it keeps for CFF outlines; a name it does not find draws in Fallback-Latin (Inter).
TEST("own_font_found_by_libass") {
    if (!wnk::media::AssRenderer::available()) return;
    const std::string dir = std::string(VPLAYER_TEST_FONT).substr(0, std::string(VPLAYER_TEST_FONT).rfind('/') + 1);
    auto bytes = [&dir](const char *file) {
        std::FILE *f = std::fopen((dir + file).c_str(), "rb");
        std::vector<uint8_t> out;
        if (f == nullptr) return out;
        uint8_t buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.insert(out.end(), buf, buf + n);
        std::fclose(f);
        return out;
    };
    // The drawn line's extent and ink: another face gives another.
    auto drawn = [&](const std::string &font) {
        std::string err;
        auto r = wnk::media::AssRenderer::create(VPLAYER_TEST_FONT, &err);
        if (r == nullptr) return std::string("no renderer");
        r->add_font("Ubuntu-M.ttf", bytes("Ubuntu-M.ttf"));
        r->add_font("Fallback-Latin.ttf", bytes("Fallback-Latin.ttf"));
        if (!r->set_track(subtitle_ass_header({}, 0, font))) return std::string("no track");
        wnk::media::SubtitleCue cue;
        cue.start_us = 0;
        cue.end_us = 5'000'000;
        cue.ass_events.push_back(plain_ass_event("Hamburgefonstiv", 1));
        r->add_events(cue);
        std::vector<wnk::media::AssRenderer::Region> regions;
        bool changed = false;
        if (!r->render(1'000'000, 1920, 1080, 1920, 1080, &regions, &changed)) return std::string("no frame");
        int left = 1920, right = 0;
        long ink = 0;
        for (const auto &g : regions) {
            left = std::min(left, g.x), right = std::max(right, g.x + g.width);
            for (size_t i = 3; i < g.rgba.size(); i += 4) ink += g.rgba[i];
        }
        return std::to_string(right - left) + " px, ink " + std::to_string(ink);
    };
    const std::string inter = drawn({}), full = drawn("Ubuntu Medium"), postscript = drawn("Ubuntu-Medium");
    std::printf("Inter %s | Ubuntu Medium %s | Ubuntu-Medium %s\n", inter.c_str(), full.c_str(), postscript.c_str());
    CHECK(drawn({}) == inter);  // the drawn line repeats: a difference is the face
    CHECK(full != inter);
    // The PostScript name of a TrueType face is not found: the line stays in Inter, as any unknown name.
    CHECK(postscript == drawn("No Such Font"));
    CHECK(postscript != full);
}

TEST("subtitle header: each line takes its direction from its text") {
    const std::string header = subtitle_ass_header(SubtitleLook{}, 0);
    CHECK(header.find(",-1\n\n[Events]") != std::string::npos);
}
