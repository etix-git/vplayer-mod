// SPDX-License-Identifier: GPL-3.0-or-later
// The colour themes (ui/palette.hpp): the list, their contrast, the icons' recolouring and the copy
// read at start.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "ui/palette.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <set>
#include <string>
#include <unistd.h>

using namespace vplayer::ui;

TEST("palettes_listed") {
    const auto &l = palettes();
    CHECK(l.size() >= 2);
    CHECK(l.size() <= 12);
    CHECK_EQ(std::string(l.front().id), std::string("graphite"));  // the default: the look before themes
    CHECK_EQ(l.front().accent, kIconAccent);
    std::set<std::string> ids;
    for (const auto &p : l) {
        CHECK(ids.insert(p.id).second);  // unique
        CHECK(std::string(p.name).size() > 0);
    }
    CHECK_EQ(std::string(find_palette("midnight").id), std::string("midnight"));
    CHECK_EQ(std::string(find_palette("").id), std::string("graphite"));
    CHECK_EQ(std::string(find_palette("no such theme").id), std::string("graphite"));
    CHECK_EQ(palette_index("no such theme"), 0);
    CHECK_EQ(palette_index(l.back().id), static_cast<int>(l.size() - 1));
}

// All dark, and readable: the text on the lightest surface, the accent on the screens, the accent's text.
TEST("palettes_dark_and_readable") {
    for (const auto &p : palettes()) {
        CHECK(relative_luminance(p.background) < 0.01f);
        CHECK(relative_luminance(p.surface) < 0.02f);
        CHECK(relative_luminance(p.panel) < 0.01f);
        CHECK(contrast_ratio(kText, p.raised_focused) >= 7.0f);
        CHECK(contrast_ratio(kMuted, p.raised) >= 4.5f);
        CHECK(contrast_ratio(p.accent, p.background) >= 4.5f);
        CHECK(contrast_ratio(p.accent, p.surface) >= 4.5f);
        CHECK(contrast_ratio(p.on_accent, p.accent) >= 4.5f);
    }
}

TEST("colour_math") {
    CHECK_EQ(mix_rgb(0xFFFFFF, 0x000000, 0.5f), 0x808080u);
    CHECK_EQ(mix_rgb(0x123456, 0xABCDEF, 1.0f), 0x123456u);
    CHECK_EQ(mix_rgb(0x123456, 0xABCDEF, 0.0f), 0xABCDEFu);
    CHECK(contrast_ratio(0xFFFFFF, 0x000000) > 20.9f);
    CHECK(contrast_ratio(0x777777, 0x777777) < 1.01f);
    CHECK_EQ(accent_dim(kIconAccent), 0xE67C00u);  // near the icons' own darker shade (E86A00)
}

TEST("recolor_svg") {
    const std::string svg = R"(<svg><path stroke="#FF8A00"/><path stroke="#ff8a00"/><path fill="#E86A00"/>)"
                            R"(<path stroke="#F5F5F7"/></svg>)";
    const std::string out = recolor_svg(svg, 0x4DA3FF, 0x2B80DD);
    CHECK_EQ(out, std::string(R"(<svg><path stroke="#4DA3FF"/><path stroke="#4DA3FF"/><path fill="#2B80DD"/>)"
                              R"(<path stroke="#F5F5F7"/></svg>)"));
    CHECK_EQ(recolor_svg("<svg/>", 0x4DA3FF, 0x2B80DD), std::string("<svg/>"));
    // The default theme's own colours: unchanged.
    CHECK_EQ(recolor_svg(R"(stroke="#FF8A00" fill="#E86A00")", kIconAccent, kIconAccentDim),
             std::string(R"(stroke="#FF8A00" fill="#E86A00")"));
}

TEST("theme_cache") {
    char tmpl[] = "/tmp/vplayer-theme-XXXXXX";
    REQUIRE(::mkdtemp(tmpl) != nullptr);
    const std::string dir = tmpl;
    CHECK_EQ(read_theme_cache(dir), std::string());  // none yet
    CHECK_EQ(read_theme_cache(""), std::string());
    CHECK(write_theme_cache(dir, "midnight"));
    CHECK_EQ(read_theme_cache(dir), std::string("midnight"));
    CHECK(write_theme_cache(dir, "oled"));  // replaced
    CHECK_EQ(read_theme_cache(dir), std::string("oled"));
    {
        std::ofstream f(dir + "/theme", std::ios::trunc);
        f << "lime\r\n";  // edited by hand
    }
    CHECK_EQ(read_theme_cache(dir), std::string("lime"));
    CHECK(!write_theme_cache(dir + "/missing", "lime"));
    CHECK(!write_theme_cache("", "lime"));
    std::remove((dir + "/theme").c_str());
    ::rmdir(dir.c_str());
}

// The focus's colours: white first (the default), unique ids, and the dark text on each readable
// (the kit's on_focus_fill and its softer second line).
TEST("focus_colours_read") {
    const auto &l = focus_colours();
    CHECK_EQ(l.size(), size_t{24});
    CHECK_EQ(std::string(l.front().id), std::string("white"));
    CHECK_EQ(l.front().rgb, kText);
    std::set<std::string> ids;
    for (const auto &c : l) {
        CHECK(ids.insert(c.id).second);
        // Solid: dark text 6.5:1 on the light ones, white text 4.5:1 on the dark ones.
        const FocusLook solid = focus_look(c.rgb, 0, palettes().front().surface);
        CHECK_EQ(solid.shown, c.rgb);
        CHECK(contrast_ratio(solid.shown, solid.on) >= (solid.on == kOnFocus ? 6.5f : 4.5f));
        // At every transparency over every theme's surface: the text picked still reads (4.4:1 at the
        // worst, where dark and white text read alike), its second line 2.5:1.
        for (int t = 0; t <= kFocusTransparencyMax; t += kFocusTransparencyStep) {
            for (const auto &p : palettes()) {
                const FocusLook f = focus_look(c.rgb, t, p.surface);
                CHECK(contrast_ratio(f.shown, f.on) >= 4.4f);
                CHECK(contrast_ratio(f.shown, f.on_soft) >= 2.5f);
                CHECK(f.ring_opacity() >= kFocusRingMinOpacity);
            }
        }
    }
    CHECK(focus_look(0xFFFFFF, 0, 0x17171F).on == kOnFocus);
    CHECK(focus_look(0x2563EB, 0, 0x17171F).on == kOnFocusLight);  // dark blue: white text
    CHECK(focus_look(0xFFFFFF, 90, 0x17171F).on == kOnFocusLight);  // white, almost clear: white text
    CHECK(std::fabs(focus_look(0xFFFFFF, 40, 0x000000).opacity - 0.6f) < 1e-6f);
    CHECK_EQ(std::string(find_focus_colour("pink").id), std::string("pink"));
    CHECK_EQ(std::string(find_focus_colour("nope").id), std::string("white"));
    CHECK_EQ(focus_colour_index("yellow"), 2);
    CHECK_EQ(clamp_focus_transparency(-10), 0);
    CHECK_EQ(clamp_focus_transparency(44), 40);
    CHECK_EQ(clamp_focus_transparency(45), 50);
    CHECK_EQ(clamp_focus_transparency(100), 90);
}

// The focus's copy for the next start: "<id> <transparency>"; an id alone (the first copies) reads as solid.
TEST("focus_cache_round_trip") {
    const std::string dir = "test-focus-cache";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    CHECK(read_focus_cache(dir).id.empty());
    CHECK(write_focus_cache(dir, {"dark-blue", 30}));
    FocusChoice f = read_focus_cache(dir);
    CHECK_EQ(f.id, std::string("dark-blue"));
    CHECK_EQ(f.transparency, 30);
    {
        std::ofstream o(dir + "/focus", std::ios::trunc);
        o << "yellow\n";
    }
    f = read_focus_cache(dir);
    CHECK_EQ(f.id, std::string("yellow"));
    CHECK_EQ(f.transparency, 0);
    std::filesystem::remove_all(dir);
}

// The text's colours: white first (the default, the text before the setting), all light, and readable
// on every theme's rows.
TEST("text_colours_read") {
    const auto &l = text_colours();
    REQUIRE(l.size() >= 2);
    CHECK_EQ(std::string(l.front().id), std::string("white"));
    CHECK_EQ(l.front().rgb, kText);
    CHECK_EQ(l.front().soft, kTextSoft);
    CHECK_EQ(l.front().muted, kMuted);
    std::set<std::string> ids;
    for (const auto &t : l) {
        CHECK(ids.insert(t.id).second);
        CHECK(std::string(t.name).size() > 0);
        CHECK(relative_luminance(t.soft) <= relative_luminance(t.rgb));
        CHECK(relative_luminance(t.muted) < relative_luminance(t.soft));
        for (const auto &p : palettes()) {
            CHECK(contrast_ratio(t.rgb, p.raised_focused) >= 7.0f);
            CHECK(contrast_ratio(t.soft, p.raised_focused) >= 7.0f);
            CHECK(contrast_ratio(t.muted, p.raised) >= 4.5f);
        }
    }
    CHECK_EQ(std::string(find_text_colour("cream").id), std::string("cream"));
    CHECK_EQ(std::string(find_text_colour("").id), std::string("white"));
    CHECK_EQ(std::string(find_text_colour("nope").id), std::string("white"));
    CHECK_EQ(text_colour_index("nope"), 0);
    CHECK_EQ(text_colour_index(l.back().id), static_cast<int>(l.size() - 1));
}

TEST("text_colour_and_background_caches") {
    const std::string dir = "test-look-cache";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    CHECK(read_text_colour_cache(dir).empty());
    CHECK(read_solid_background_cache(dir));  // none: solid, the default
    CHECK(write_text_colour_cache(dir, "mint"));
    CHECK_EQ(read_text_colour_cache(dir), std::string("mint"));
    CHECK(write_solid_background_cache(dir, false));
    CHECK(!read_solid_background_cache(dir));
    CHECK(write_solid_background_cache(dir, true));
    CHECK(read_solid_background_cache(dir));
    {
        std::ofstream o(dir + "/background", std::ios::trunc);
        o << "something else\n";  // anything but "accents": solid
    }
    CHECK(read_solid_background_cache(dir));
    CHECK(read_solid_background_cache(""));
    std::filesystem::remove_all(dir);
}

TEST("recolor_svg_text") {
    const std::string svg = R"(<path stroke="#F5F5F7"/><path fill="#ffffff"/><path fill="#0B0B0F"/><path stroke="#FF8A00"/>)";
    CHECK_EQ(recolor_svg_text(svg, 0xFFEBC2),
             std::string(R"(<path stroke="#FFEBC2"/><path fill="#FFEBC2"/><path fill="#0B0B0F"/><path stroke="#FF8A00"/>)"));
    CHECK_EQ(recolor_svg_text(svg, 0xFFFFFF), svg);  // white text: the icons as drawn
    CHECK(icon_in_text_colour("nav-home.svg"));
    CHECK(icon_in_text_colour("usb-white.svg"));
    CHECK(!icon_in_text_colour("nav-home-dark.svg"));
    CHECK(!icon_in_text_colour("nav-home-accent.svg"));
    CHECK(!icon_in_text_colour("logo-pylon.svg"));
    CHECK(!icon_in_text_colour("notes.txt"));
}
