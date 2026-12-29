// SPDX-License-Identifier: GPL-3.0-or-later
// The accents behind the screens (ui/backdrop.hpp): the picture, and every text colour readable on
// its brightest spot, bare and under the glass cards and rows.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "ui/backdrop.hpp"

#include <set>
#include <string>

using namespace vplayer::ui;

TEST("every_theme_glows") {
    for (const auto &p : palettes()) {
        const auto &g = glows(p);
        CHECK(g[0].rgb != 0u);  // a theme without its glows would show its solid colour
        CHECK(g[1].rgb != 0u);
        // Brighter than the background where the glow is, untouched in the corner it does not reach.
        CHECK(relative_luminance(backdrop_peak(p)) > relative_luminance(p.background));
        CHECK_EQ(backdrop_at(p, 0.0f, 0.0f), p.background);
    }
}

TEST("picture_made") {
    const Palette &p = find_palette("midnight");
    const auto a = render_backdrop(p, 32, 18);
    REQUIRE(a.size() == size_t{32} * 18 * 4);
    CHECK(render_backdrop(p, 32, 18) == a);  // the same every time (the dither too)
    for (size_t i = 3; i < a.size(); i += 4) CHECK_EQ(a[i], uint8_t{255});
    // The top-left pixel: the background, give or take the dither's level.
    const int bg_r = static_cast<int>((p.background >> 16) & 0xFF);
    CHECK(a[0] >= bg_r - 1 && a[0] <= bg_r + 1);
    // The default size, and nothing for none.
    CHECK_EQ(render_backdrop(p).size(), size_t{kBackdropW} * kBackdropH * 4);
    CHECK(render_backdrop(p, 0, 0).empty());
}

// The floors: on the brightest spot, every text colour 7:1 bare (a page's title), 5.5:1 under the
// focused glass (the rail's current section), its muted shade 4.5:1 under a glass card.
TEST("text_readable_on_the_glow") {
    for (const auto &p : palettes()) {
        const uint32_t peak = backdrop_peak(p);
        const uint32_t card = mix_rgb(0xFFFFFF, peak, kGlassSurface);
        const uint32_t row = mix_rgb(0xFFFFFF, peak, kGlassRaised);
        const uint32_t focused = mix_rgb(0xFFFFFF, peak, kGlassRaisedFocused);
        for (const auto &t : text_colours()) {
            CHECK(contrast_ratio(t.rgb, peak) >= 7.0f);
            CHECK(contrast_ratio(t.rgb, focused) >= 5.5f);
            CHECK(contrast_ratio(t.muted, card) >= 4.5f);
            CHECK(contrast_ratio(t.muted, row) >= 4.4f);
        }
        // The accent on the glow: its buttons and marks still stand out.
        CHECK(contrast_ratio(p.accent, peak) >= 3.0f);
    }
}
