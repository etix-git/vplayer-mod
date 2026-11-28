// SPDX-License-Identifier: GPL-3.0-or-later
//
// The clock over the playing video: the viewer's choices (the player panel's "Player" tab, kept in
// AppSettings) and what they mean in numbers. Colours and outline widths are the subtitles' own
// (subtitle_look.hpp). No dependencies, for the tests.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vplayer {

// It stays in its corner whatever shows: the control bar and the panel are drawn over it.
struct ClockLook {
    enum Corner { TopLeft = 0, TopRight, BottomLeft, BottomRight };
    bool show = false;              // on or off
    int corner = TopRight;
    int margin_x = 5;               // from the left or right edge, pixels of a 1080-line screen (0..100)
    int margin_y = 5;               // from the top or bottom edge (0..100)
    int size = 2;                   // 0 XS, 1 S, 2 M, 3 L, 4 XL (clock_scale)
    bool leading_zero = true;       // HH:MM; false: H:MM
    bool ampm = false;              // 12-hour, with AM or PM after it
    uint32_t colour = 0xFFFFFF;     // 0xRRGGBB
    int transparency = 0;           // percent, 0..90
    int outline = 2;                // 0 none … 4 heavy (outline_fraction)
    uint32_t outline_colour = 0x000000;
    int outline_transparency = 0;   // 0..90; the outline also fades with the text

    bool right() const { return corner == TopRight || corner == BottomRight; }
    bool bottom() const { return corner == BottomLeft || corner == BottomRight; }
    // Opacities, 0..1: the text's; the outline's (its own times the text's).
    float text_opacity() const { return 1 - transparency / 100.0f; }
    float outline_opacity() const { return text_opacity() * (1 - outline_transparency / 100.0f); }
    bool operator==(const ClockLook &o) const {
        return show == o.show && corner == o.corner && margin_x == o.margin_x && margin_y == o.margin_y &&
               size == o.size && leading_zero == o.leading_zero && ampm == o.ampm && colour == o.colour &&
               transparency == o.transparency && outline == o.outline && outline_colour == o.outline_colour &&
               outline_transparency == o.outline_transparency;
    }
    bool operator!=(const ClockLook &o) const { return !(*this == o); }
};

// Text height as a fraction of the screen's, for ClockLook::size.
float clock_scale(int size);
// The distances from the edge offered, in pixels: 0, 5, then 10 to 100 by 10.
const std::vector<int> &clock_margins();
// The offered distance nearest `px` (its index in clock_margins()).
int clock_margin_index(int px);
// The time of day as shown: "09:05" or "9:05"; with `ampm`, 12-hour: "9:05 PM", "12:00 AM".
std::string format_clock(int hour, int minute, bool leading_zero, bool ampm);

}  // namespace vplayer
