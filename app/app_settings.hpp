// SPDX-License-Identifier: GPL-3.0-or-later
//
// The viewer's settings, kept in the app's key/value store as JSON:
//   software_only   decode with libVLC only, never the TV's decoder ("Decoder" in Settings)
//   resume          start files where they stopped ("Continue where I stopped")
//   subtitles       how text subtitles look, on both decoding paths (the player panel's "Player" tab)
//   views           each screen's list or grid view and sort order ("browse", "network", ...)
//   bar_opacity, bar_margin, bar_hide_s, skip_buttons, bar_scale, play_colour   the player's control bar
//                   (the same tab)
//   clock           the clock over the playing video (the same tab)
//   panel_tabs      how the player panel's tabs show: text, icons, or both (the same tab)
//   double_back     closing the player takes a second Back, the first one asks (the same tab)
//   pip_corner, pip_size   picture in picture's box: its corner and size (the panel's Video tab; pip.hpp)
//   slideshow_s     the picture viewer's slideshow: seconds per picture ("Slideshow interval" in
//                   Settings; one of slideshow_intervals())
//   ui_clock        the clock in the app's own screens, in a corner ("Clock" in Settings)
//   root_usb_share  share USB drives the TV kept from the app, through Homebrew Channel's root
//                   service ("Share USB drives with root" in Settings; root_usb.hpp)
//   replace_tv_player  Pylon opens instead of the TV's Media Player ("Open Pylon instead of the TV's
//                   Media Player" in Settings; default_player.hpp)
//   survival_mode   scripts/survival-mode.sh on: other apps close before Pylon when the TV needs memory
//                   ("Survival mode" in Settings; pip.hpp)
//   ui_language     the UI language picked in Settings ("ru"); empty: the TV's (tr.hpp)
//   theme           the colour theme picked in Settings ("midnight"); empty: the default (ui/palette.hpp).
//                   Applied at the next start, from its copy in a file (read_theme_cache)
//   toast_place     where toasts show ("Notification position" in Settings; toast_place.hpp). Applied at
//                   the next start, from its copy in a file (read_toast_place_cache)
//   focus_colour, focus_transparency   the focus's colour ("yellow"; empty: white) and transparency
//                   (0..90 %) picked in Settings (ui/palette.hpp). Applied at once, and copied into a file
//                   for the next start's first frame (read_focus_cache)
//   solid_background  the screens' background is the theme's solid colour; false: its accents glow behind
//                   them, with glass cards ("Solid background" in Settings; ui/backdrop.hpp). The next start,
//                   from its copy in a file (read_solid_background_cache)
//   text_colour     the interface's text colour ("cream"); empty: white (ui/palette.hpp text_colours). The
//                   next start, from its copy (read_text_colour_cache)
//   ui_font         the interface's font: its two files, "<regular>|<bold>" (font_catalog.hpp); empty:
//                   Pylon Default (Inter). The next start, from its copy (read_font_cache)
//   subtitle_font   the subtitles' font (Settings → Subtitles): "<regular>|<bold>" like ui_font, "ui" for the
//                   interface's, empty: Pylon Default (subtitle_font_for). From the next file opened
#pragma once

#include "clock_look.hpp"
#include "subtitle_look.hpp"

#include "wnk/async/async.hpp"
#include "wnk/storage/kv.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vplayer {

// A screen's view: a list instead of the grid, and its sort (SortMode: 0 name, 1 newest, 2 oldest).
struct ViewPrefs {
    bool list = false;
    int sort = 0;
    bool operator==(const ViewPrefs &o) const { return list == o.list && sort == o.sort; }
};

struct AppSettings {
    bool software_only = false;
    bool resume = true;
    SubtitleLook subtitles;
    bool audio_pcm = false;    // the TV decoder always gets decoded PCM (no passthrough, no AC-3)
    bool disc_menus = true;     // DVD and Blu-ray images start at their menu (the software path)
    std::string audio_language;     // ISO 639-1 ("en"); empty: the file's default track
    std::string subtitle_language;  // ISO 639-1; "any": the first track; empty: as the file says
    // Text subtitles that are not UTF-8 and declare no encoding: an iconv name ("Windows-1251");
    // empty: Automatic, from the subtitle or UI language (subtitle_encoding.hpp)
    std::string subtitle_encoding;
    std::map<std::string, ViewPrefs> views;  // by screen
    int bar_opacity = 100;  // the control bar's (and the picture viewer's panel's) opacity, 40..100
    int bar_margin = 0;    // its distance from the screen's bottom edge (0..160; 0: a band across the screen)
    int bar_hide_s = 4;    // it hides after this many idle seconds of playing video (1..10)
    bool skip_buttons = false;  // its −10 s / +10 s buttons beside play
    int bar_scale = 100;        // its size, percent: 50..100 by 10 (100: as before; kBarScales in player_screen.cpp)
    int play_colour = 1;        // its play button: 0 none (as the other buttons), 1 white, 2 the theme's accent
    int panel_tabs = 0;         // the player panel's tabs: 0 text, 1 icons, 2 icons and text
    bool double_back = true;    // the player closes on a second Back (false: on the first)
    int pip_corner = ClockLook::BottomRight;  // picture in picture's corner (ClockLook::Corner's order)
    int pip_size = 2;                         // its size: 0 XS, 1 S, 2 M, 3 L, 4 XL (pip::box)
    int slideshow_s = 5;        // the picture viewer's slideshow, seconds per picture (slideshow_intervals())
    ClockLook clock;
    UiClock ui_clock;
    bool root_usb_share = false;  // run scripts/usb-mount.sh as root for unshared drives (root_usb.hpp)
    bool replace_tv_player = false;  // scripts/default-player.sh on (default_player.hpp)
    bool survival_mode = false;      // scripts/survival-mode.sh on (pip.hpp)
    std::string ui_language;  // the UI language picked in Settings ("ru"); empty: the TV's (tr.hpp)
    std::string theme;        // the colour theme's id ("midnight"); empty: the default (ui/palette.hpp)
    int toast_place = 0;      // ToastPlace (toast_place.hpp): 0 the default, above the player's controls
    std::string focus_colour;  // the focus's colour id ("yellow"); empty: white (ui/palette.hpp)
    int focus_transparency = 0;  // percent, 0..90 by 10 (clamp_focus_transparency)
    bool solid_background = true;  // false: the theme's accents behind the screens (ui/backdrop.hpp)
    std::string text_colour;       // the text's colour id ("cream"); empty: white (ui/palette.hpp)
    std::string ui_font;           // "<regular>|<bold>" files (font_catalog.hpp); empty: Pylon Default
    std::string subtitle_font;     // the same, or kSubtitleFontAsInterface ("ui"); empty: Pylon Default
};

// The slideshow intervals offered in Settings, in seconds: 2, 5, 10, 20, 30, 60.
const std::vector<int> &slideshow_intervals();

// The languages offered in Settings (name, ISO 639-1 code), in the order shown.
struct Language {
    const char *name;  // English, N_() marked: shown as tr(name)
    const char *code;
};
const std::vector<Language> &languages();
// Whether a track's language tag ("eng", "en", "ger", "deu", "pt-BR"...) is `code` (ISO 639-1).
bool language_matches(const std::string &track_language, const std::string &code);

std::string settings_json(const AppSettings &s);
AppSettings settings_from_json(const std::string &json);
// Blocking (a worker). The defaults when nothing is stored or it cannot be read.
AppSettings read_settings(wnk::storage::KeyValueStore *store);
// The same, but nothing when there is no store or reading failed (the defaults: none were stored).
std::optional<AppSettings> read_settings_checked(wnk::storage::KeyValueStore *store);
void save_settings(wnk::storage::KeyValueStore *store, const AppSettings &s, wnk::async::WorkerPool &pool);
// The same, blocking (a worker): false when it was not stored.
bool store_settings(wnk::storage::KeyValueStore *store, const AppSettings &s);

}  // namespace vplayer
