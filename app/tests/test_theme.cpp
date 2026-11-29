// SPDX-License-Identifier: GPL-3.0-or-later
// The colour themes (ui/palette.hpp): the list, their contrast, the icons' recolouring and the copy
// read at start.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "ui/palette.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <unistd.h>

using namespace vplayer::ui;

TEST("palettes_listed") {
    const auto &l = palettes();
    CHECK(l.size() >= 2);
    CHECK(l.size() <= 10);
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
