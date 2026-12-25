// SPDX-License-Identifier: GPL-3.0-or-later
//
// The colour themes (Settings → Appearance → Theme): built-in, all dark. A theme gives the screens'
// backgrounds and surfaces, the accent and the player's panel; the text colours are the same in all of
// them. The id picked is kept in AppSettings::theme and, for the next start, copied into a file read
// before the UI exists (the kit takes its Theme once, before the app's settings can be read).
// No UI dependencies, for the tests.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vplayer::ui {

// Colours as 0xRRGGBB.
struct Palette {
    const char *id;    // stored ("midnight")
    const char *name;  // English, N_() marked: shown as tr(name)
    uint32_t background;      // screens
    uint32_t surface;         // cards, tab bar, icon buttons, list rows
    uint32_t raised;          // one step above a surface
    uint32_t raised_focused;  // a focused row
    uint32_t accent;
    uint32_t on_accent;       // text and marks on the accent
    uint32_t panel;           // the player's control bar and panel (their alpha is the player's)
};

// The text, the same in every theme.
// Bright on purpose (read from across a room): pure white, and secondary text only a step down.
inline constexpr uint32_t kText = 0xFFFFFF, kTextSoft = 0xECECF2, kMuted = 0xD4D4DE, kTextDisabled = 0x6A6A78;
// The accent the SVG icons are drawn in (their two shades).
inline constexpr uint32_t kIconAccent = 0xFF8A00, kIconAccentDim = 0xE86A00;

// The themes, in the order shown; the first is the default.
const std::vector<Palette> &palettes();
// The theme with that id; the default for an unknown or empty one.
const Palette &find_palette(const std::string &id);
// Its index in palettes() (0 for an unknown id).
int palette_index(const std::string &id);

// `t` of `a` over `b` (0..1), per channel.
uint32_t mix_rgb(uint32_t a, uint32_t b, float t);
// WCAG relative luminance (0..1) and the contrast ratio of two colours (1..21).
float relative_luminance(uint32_t rgb);
float contrast_ratio(uint32_t a, uint32_t b);
// The shade for kIconAccentDim: the accent a tenth darker.
uint32_t accent_dim(uint32_t accent);

// An SVG with the icons' accent shades (kIconAccent, kIconAccentDim, either case) in `accent` and
// `dim` instead.
std::string recolor_svg(std::string svg, uint32_t accent, uint32_t dim);

// The theme's copy for the next start: `dir`/theme, its id on one line. Empty when there is none.
std::string read_theme_cache(const std::string &dir);
bool write_theme_cache(const std::string &dir, const std::string &id);

}  // namespace vplayer::ui
