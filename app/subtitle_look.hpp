// SPDX-License-Identifier: GPL-3.0-or-later
//
// How text subtitles look: the viewer's choices (the player panel's "Player" tab, kept in AppSettings)
// and what they mean in numbers, shared by both decoding paths. No dependencies, for the tests.
#pragma once

#include <cstdint>
#include <vector>

namespace vplayer {

// Text subtitles: SubRip, WebVTT, MP4 text, teletext, captions. Styled ASS/SSA and picture subtitles
// (PGS, DVD, DVB) keep their own look.
struct SubtitleLook {
    enum Position { Bottom = 0, Top, Left, Right };  // Left/Right: the middle of that side
    int size = 1;                    // 0 small, 1 normal, 2 large, 3 huge (subtitle_scale)
    uint32_t colour = 0xFFFFFF;      // 0xRRGGBB
    int transparency = 0;            // percent, 0..90
    int outline = 2;                 // 0 none, 1 thin, 2 normal, 3 thick, 4 heavy (outline_fraction)
    uint32_t outline_colour = 0x000000;
    int outline_transparency = 0;    // 0..90; the outline also fades with the text
    uint32_t box_colour = 0x000000;  // the background box behind the lines
    int box_transparency = 100;      // 0..100; 100: no box
    int position = Bottom;
    int margin = 80;                 // distance from that edge, in pixels of a 1080-line screen (0..300)

    bool box() const { return box_transparency < 100; }
    // Opacities, 0..1: the text's; the outline's (its own times the text's); the box's.
    float text_opacity() const { return 1 - transparency / 100.0f; }
    float outline_opacity() const { return text_opacity() * (1 - outline_transparency / 100.0f); }
    float box_opacity() const { return 1 - box_transparency / 100.0f; }
    bool operator==(const SubtitleLook &o) const {
        return size == o.size && colour == o.colour && transparency == o.transparency && outline == o.outline &&
               outline_colour == o.outline_colour && outline_transparency == o.outline_transparency &&
               box_colour == o.box_colour && box_transparency == o.box_transparency && position == o.position &&
               margin == o.margin;
    }
    bool operator!=(const SubtitleLook &o) const { return !(*this == o); }
};

// The colours offered: the 16 basic (VGA, CSS) colours, VLC's own list, and the app's orange accent
// (col::accent, the seek bar's), in the order shown.
struct NamedColour {
    const char *name;
    uint32_t rgb;
};
const std::vector<NamedColour> &subtitle_colours();
// Text height as a fraction of the picture's, for SubtitleLook::size.
float subtitle_scale(int size);
// The outline's width as a fraction of the text size, for SubtitleLook::outline.
float outline_fraction(int outline);

}  // namespace vplayer
