// SPDX-License-Identifier: GPL-3.0-or-later
//
// The accents behind the screens (Settings → Appearance → Solid background, off): the theme's
// background with soft glows of its colours, made once as a small picture that the renderer stretches
// over the screen (its linear filter keeps it smooth). No UI dependencies, for the tests.
#pragma once

#include "ui/palette.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace vplayer::ui {

// A glow: an ellipse of colour fading out from its middle. The middle is in the screen's units (0..1
// across and down); the radii are in screen heights, so equal radii make a circle on a 16:9 screen.
struct Glow {
    float x, y;
    float rx, ry;
    uint32_t rgb;  // at the middle, screened over the background (0x000000: none)
};

// The theme's glows: a large one top right in its accent's hue, one bottom left in a neighbouring hue,
// and a faint one between them. The brightest spot stays dark enough for every text colour (the
// floors in tests/test_theme.cpp).
const std::array<Glow, 3> &glows(const Palette &p);

// The picture: `w`×`h` RGBA, opaque, top row first. The glows are screened over the background, with
// a dither of one level against banding.
inline constexpr int kBackdropW = 320, kBackdropH = 180;
std::vector<uint8_t> render_backdrop(const Palette &p, int w = kBackdropW, int h = kBackdropH);

// The colour at (x, y) in the screen's units, without the dither.
uint32_t backdrop_at(const Palette &p, float x, float y);
// The brightest colour in it (sampled on a 65×37 grid), for the contrast floors.
uint32_t backdrop_peak(const Palette &p);

}  // namespace vplayer::ui
