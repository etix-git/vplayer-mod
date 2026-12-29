// SPDX-License-Identifier: GPL-3.0-or-later
//
// The colour themes (Settings → Appearance → Theme): built-in, all dark. A theme gives the screens'
// backgrounds and surfaces, the accent and the player's panel; the text has its own colour (Text colour),
// the same in every theme. The ids picked are kept in AppSettings and, for the next start, copied into
// files read before the UI exists (the kit takes its Theme once, before the app's settings can be read).
// No UI dependencies, for the tests.
#pragma once

#include <algorithm>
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

// The text's colours (Settings → Appearance → Text colour), the same in every theme. Bright on purpose
// (read from across a room): white by default, and secondary text only a step down.
struct TextColour {
    const char *id;    // stored ("cream")
    const char *name;  // English, N_() marked: shown as tr(name)
    uint32_t rgb;      // titles and rows
    uint32_t soft;     // idle navigation items
    uint32_t muted;    // secondary lines
};
const std::vector<TextColour> &text_colours();  // the first, white, is the default
const TextColour &find_text_colour(const std::string &id);
int text_colour_index(const std::string &id);  // 0 for an unknown id
// The default's (white) and the disabled text's, which is the same for every colour.
inline constexpr uint32_t kText = 0xFFFFFF, kTextSoft = 0xECECF2, kMuted = 0xD4D4DE, kTextDisabled = 0x6A6A78;
// Its copy for the next start: `dir`/text-colour, the id on one line.
std::string read_text_colour_cache(const std::string &dir);
bool write_text_colour_cache(const std::string &dir, const std::string &id);

// The background (Settings → Appearance → Solid background): the theme's solid colour, or with its
// accents glowing behind the screens (ui/backdrop.hpp). With the accents the app's own cards, rows and
// rail are glass: white at these opacities over the glow. The player's panels, dialogs and toasts stay
// solid: they can be over a video.
inline constexpr float kGlassSurface = 0.06f, kGlassRaised = 0.09f, kGlassRaisedFocused = 0.13f;
inline constexpr float kGlassBorder = 0.10f;  // the hairline round glass cards
// Its copy for the next start: `dir`/background, "solid" or "accents". Solid when there is none.
bool read_solid_background_cache(const std::string &dir);
bool write_solid_background_cache(const std::string &dir, bool solid);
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
// The same for the icons' white (#FFFFFF and #F5F5F7, either case), in the text's colour `text`.
std::string recolor_svg_text(std::string svg, uint32_t text);
// Whether the icon file `name` ("nav-home.svg") is drawn in the text's colour: not its "-dark" (on the
// focus) and "-accent" forms, nor the app's mark.
bool icon_in_text_colour(const std::string &name);

// The theme's copy for the next start: `dir`/theme, its id on one line. Empty when there is none.
std::string read_theme_cache(const std::string &dir);
bool write_theme_cache(const std::string &dir, const std::string &id);

// The focus's colours (Settings → Appearance → Focus colour): the fill of a focused row or button and
// the ring around others, white by default. Light ones carry dark text, the dark ones white text.
struct FocusColour {
    const char *id;    // stored ("yellow")
    const char *name;  // English, N_() marked: shown as tr(name)
    uint32_t rgb;
};
// Text on a focus fill (as the kit's Theme::on_focus_fill) and its softer second line: dark on a light
// fill, white on a dark one.
inline constexpr uint32_t kOnFocus = 0x0B0B0F, kOnFocusSoft = 0x3A3A46;
inline constexpr uint32_t kOnFocusLight = 0xFFFFFF, kOnFocusLightSoft = 0xDCDCE4;
// The transparency offered (Settings → Appearance → Focus transparency), percent, as the clock's: 0..90 by 10.
inline constexpr int kFocusTransparencyMax = 90, kFocusTransparencyStep = 10;
// The ring round buttons is a thin line: never more transparent than this, or the focus is lost.
inline constexpr float kFocusRingMinOpacity = 0.5f;
const std::vector<FocusColour> &focus_colours();  // the first, white, is the default
const FocusColour &find_focus_colour(const std::string &id);
int focus_colour_index(const std::string &id);  // 0 for an unknown id
// `percent` within 0..90, to the nearest step of 10.
inline int clamp_focus_transparency(int percent) {
    const int p = std::clamp(percent, 0, kFocusTransparencyMax);
    return (p + kFocusTransparencyStep / 2) / kFocusTransparencyStep * kFocusTransparencyStep;
}

// The focus as drawn: the colour at its opacity over `under` (the theme's surface: rows and the panel),
// and the text on that, dark or white, whichever stands out more.
struct FocusLook {
    uint32_t rgb = 0xFFFFFF;
    float opacity = 1;      // 1 - transparency
    uint32_t shown = 0xFFFFFF;  // the fill as seen over `under`
    uint32_t on = kOnFocus, on_soft = kOnFocusSoft;
    float ring_opacity() const { return opacity < kFocusRingMinOpacity ? kFocusRingMinOpacity : opacity; }
};
FocusLook focus_look(uint32_t rgb, int transparency, uint32_t under);

// Its copy for the next start, as the theme's: `dir`/focus, "<id> <transparency>" on one line (an id
// alone: no transparency).
struct FocusChoice {
    std::string id;
    int transparency = 0;
};
FocusChoice read_focus_cache(const std::string &dir);
bool write_focus_cache(const std::string &dir, const FocusChoice &focus);

}  // namespace vplayer::ui
