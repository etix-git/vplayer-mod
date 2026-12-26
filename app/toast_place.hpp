// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where toasts show ("Notification position" in Settings): the default, above the player's control
// band, or 24 px from the screen's edges at the bottom or top, centred, left or right.
//
// The kit puts a toast's pill by two things: Theme::toast_bottom (its top, this far above the screen's
// bottom edge), which it takes once, before the Ui exists, and Ui::set_toast_span (the part of the
// screen it is centred in). So the place picked in Settings takes effect from the next start, from a
// copy in a file read in main() (as the colour theme's); the stored settings cannot be read that early.
// A span one pixel wide at a side puts the pill against it: the kit keeps a toast 24 px inside the
// screen.
#pragma once

#include <string>

namespace vplayer {

enum ToastPlace : int { kToastDefault, kToastBottomCentre, kToastBottomLeft, kToastBottomRight,
                        kToastTopCentre, kToastTopLeft, kToastTopRight, kToastPlaces };

inline int clamp_toast_place(int place) { return place >= 0 && place < kToastPlaces ? place : kToastDefault; }

// "default", "bottom-centre", "top-right"... (for the log).
const char *toast_place_id(int place);

inline constexpr float kToastEdge = 24;  // from the screen's edges (the kit's own at the sides)
// The pill's height: the kit's line height of the bold UI font at the theme's text size (28: its
// renderer scales a face so ascent and descent fill the size, and Inter has no line gap) and its 36.
// The font is not loaded yet when the theme is made, hence the number.
inline constexpr float kToastPill = 28 + 36;

// Theme::toast_bottom for `place` on a canvas `canvas_h` tall; the default: `default_bottom`.
float toast_bottom_for(int place, float default_bottom, float canvas_h);

struct ToastSpan {
    float left = 0, right = 0;  // Ui::set_toast_span; (0, 0): the whole width
};
// The span toasts are centred in. A side panel from `panel_left` to the right edge (0: none) keeps
// the centred and right-hand ones left of it, as the default does.
ToastSpan toast_span_for(int place, float canvas_w, float panel_left = 0);

// The place's copy for the next start, in `dir` (main.cpp: theme_cache_dir). Default when there is
// none or it cannot be read.
int read_toast_place_cache(const std::string &dir);
bool write_toast_place_cache(const std::string &dir, int place);

// The default place's height: above the player's control bar, which reaches `bar_top` up the screen
// (PlayerScreen::bar_top: its size and distance, picked in the player), the pill 24 clear of it;
// never lower than `theme_bottom` (the look before the bar had sizes).
float toast_default_bottom(float bar_top, float theme_bottom);
// Where the bar reaches, copied for the next start (as the place); 0 when there is no copy.
float read_bar_top_cache(const std::string &dir);
bool write_bar_top_cache(const std::string &dir, float bar_top);

}  // namespace vplayer
