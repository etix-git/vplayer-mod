// SPDX-License-Identifier: GPL-3.0-or-later
//
// The interface's font (Settings → Appearance → Font): the families in the app's fonts/ folder (Pylon
// Default, which is Inter, first; Ubuntu; any a user put there) and the TV's own in /usr/share/fonts,
// used where they are. Each family gives two files: one for the text (Pylon Default's is Inter
// SemiBold) and one for its bold (Inter ExtraBold). The choice is kept in AppSettings::ui_font and, for the next start, copied
// into a file: the kit loads its two fonts once, before the UI exists. No UI here, for the tests.
#pragma once

#include <string>
#include <vector>

namespace vplayer {

// One font file, from its own tables (name, OS/2, head).
struct FontFileInfo {
    std::string path;
    std::string family;  // the typographic family (name ID 16, else 1 without its weight words)
    std::string style;   // its subfamily (17, else 2): "SemiBold"
    // Its full name (4): "Ubuntu Medium". libass finds a TrueType face by that or its family (1), the
    // PostScript name (6) only for CFF outlines (as Windows does).
    std::string full_name;
    int weight = 400;    // OS/2 usWeightClass
    bool italic = false;
    bool variable = false;  // has an fvar table: the kit draws its default instance only
    bool ok = false;        // a font the kit draws: TrueType or OpenType CFF (not CFF2, WOFF, WOFF2)
};
// The file's header and tables only, read in place (a 20 MB CJK face costs a few reads).
FontFileInfo read_font_info(const std::string &path);
// The same from the file's bytes (or its start, as far as its tables reach).
FontFileInfo parse_font_info(const std::string &bytes, const std::string &path = {});

// A family as offered: its name and its two files.
struct FontFamily {
    std::string name;
    std::string regular;  // the text's file: the upright face nearest weight 600
    std::string bold;     // the bold's: the face nearest 800 heavier than that, else the same file
    int regular_weight = 400, bold_weight = 400;
    bool system = false;  // the TV's (/usr/share/fonts), not the app's fonts/
    bool pylon_default = false;  // Pylon's own (Inter), named kPylonDefaultName and offered first
};
// The upright, drawable faces grouped into families by name (case aside), sorted by name.
std::vector<FontFamily> group_families(const std::vector<FontFileInfo> &files, bool system);

// The letters the interface needs from a font: A-Z, a-z, 0-9 and those of the UI language ("ru": the
// Cyrillic alphabet, "de": its umlauts and ß, "sr": Latin with č ć đ š ž, as Pylon's Serbian is).
std::u32string required_letters(const std::string &language);

// The families on this TV: the app's fonts/ (not its Fallback-* files) and `system_dir`'s, each with
// every letter `language` needs, Pylon Default first. Blocking (a worker): opens every candidate file.
std::vector<FontFamily> scan_font_families(const std::string &app_dir, const std::string &language,
                                           const std::string &system_dir = "/usr/share/fonts");

// The setting, "<regular>|<bold>": paths relative to the app's folder for its own fonts, absolute for
// the TV's. Empty: Pylon Default.
struct FontChoice {
    std::string regular, bold;
    bool empty() const { return regular.empty(); }
    bool operator==(const FontChoice &o) const { return regular == o.regular && bold == o.bold; }
};
FontChoice parse_font_choice(const std::string &text);
std::string font_choice_text(const FontChoice &c);
// A family's choice: paths under `app_dir` made relative to it ("fonts/Ubuntu-M.ttf").
FontChoice font_choice_for(const FontFamily &f, const std::string &app_dir);
// Pylon's own font, Inter, as every version before the setting had it: the choice for it is empty. Its
// name in the list and in Settings, the same in every language.
inline constexpr const char *kDefaultFontRegular = "fonts/Inter-SemiBold.ttf";
inline constexpr const char *kDefaultFontBold = "fonts/Inter-ExtraBold.ttf";
inline constexpr const char *kPylonDefaultName = "Pylon Default";
bool is_default_font(const FontChoice &c);

// The file a stored path names: under `app_dir` when relative.
std::string font_file(const std::string &app_dir, const std::string &path);
// The path for the kit's AppConfig::font_regular/font_bold, which it always puts after app_dir + "/":
// relative ones as they are, absolute ones through enough "../" to reach the root.
std::string kit_font_path(const std::string &app_dir, const std::string &path);
// The family's name for a choice: Pylon Default for the default, else its file's family, or the file
// name without its extension.
std::string font_choice_name(const std::string &app_dir, const FontChoice &c);

// The subtitles' font (AppSettings::subtitle_font, Settings → Subtitles): a choice as above, this for the
// interface's, or empty for Pylon Default.
inline constexpr const char *kSubtitleFontAsInterface = "ui";
// The files subtitles are drawn with, absolute, paired as Pylon Default pairs them: `text` where it has
// Inter SemiBold (libass's default font, VLC's freetype-font), `bold` where it has Inter ExtraBold (plain
// text on the TV decoder's path, which the kit draws in its bold).
struct SubtitleFont {
    std::string name;  // Pylon Default, or the family's
    std::string text, bold;
    // The text face's full name, which the ASS style made for text subtitles names (libass finds the
    // attached face by it); empty for Pylon Default, whose style keeps "Inter", and for a name with a
    // comma, which a style line cannot hold.
    std::string ass_name;
    bool pylon_default = true;
    std::string missing;  // a chosen file that is not there: Pylon Default instead
};
// `ui_in_use`: the interface's font this start draws with (empty: Pylon Default).
SubtitleFont subtitle_font_for(const std::string &stored, const FontChoice &ui_in_use, const std::string &app_dir);

// Whether the kit can start with these files: both open as fonts and have the Latin letters and digits
// (a missing font stops the kit's start). `why`: what is wrong, for the log.
bool font_choice_usable(const std::string &app_dir, const FontChoice &c, std::string *why = nullptr);

// How high the digits of the font in `path` stand above the baseline, as a share of the size the kit
// draws text at (its ascent to descent: Inter's 0.60); 0 when it cannot be read.
float digit_height(const std::string &path);

// The share the clock places its digits by (set_digit_height) for the font in `path`: Inter's 0.727,
// which the clock was laid out with, times how much higher or lower its digits stand than those of
// Inter in `inter_path`. Inter itself keeps the clock where it was; 0 when either cannot be read.
float clock_digit_height(const std::string &path, const std::string &inter_path);

// A weight's usual name ("SemiBold" for 600).
const char *weight_name(int weight);

// The copies for the next start (prefs_copy.hpp): `dir`/font, the choice's text; and `dir`/font-trial,
// the choice a start is trying, emptied once its first frames were drawn. A trial still there at the
// next start means that start died with that font: Pylon Default comes back.
FontChoice read_font_cache(const std::string &dir);
bool write_font_cache(const std::string &dir, const FontChoice &c);
FontChoice read_font_trial(const std::string &dir);
bool write_font_trial(const std::string &dir, const FontChoice &c);

}  // namespace vplayer
