// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/palette.hpp"

#include "prefs_copy.hpp"
#include "tr.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vplayer::ui {

const std::vector<Palette> &palettes() {
    // Each accent stands 6:1 or more on its background, its text 6:1 or more on it; the muted text
    // 5.9:1 or more on the raised colour (tests/test_theme.cpp checks the floors).
    static const std::vector<Palette> list = {
        //  id          name                          background surface   raised    focused   accent    on accent panel
        {"graphite", N_("Graphite"),          0x0B0B0F, 0x17171F, 0x22222C, 0x2B2B37, 0xFF8A00, 0x121212, 0x121216},
        {"midnight", N_("Midnight"),          0x090D16, 0x121928, 0x1B2438, 0x26324B, 0x4DA3FF, 0x0A1220, 0x0E1524},
        {"indigo", N_("Indigo"),              0x0A0A1C, 0x13142E, 0x1C1E40, 0x272A55, 0x8C9BFF, 0x0C0E2C, 0x0E0F24},
        {"emerald", N_("Emerald"),            0x07100C, 0x101C16, 0x182920, 0x22382C, 0x34D399, 0x06140D, 0x0C1712},
        {"amethyst", N_("Amethyst"),          0x0D0A14, 0x181325, 0x221B33, 0x2E2544, 0xB98CFF, 0x140A24, 0x141020},
        {"crimson", N_("Crimson"),            0x110A0B, 0x1D1214, 0x291A1D, 0x372428, 0xFF5A67, 0x1A0608, 0x180F11},
        {"scarlet", N_("Scarlet"),            0x0C0B0B, 0x181616, 0x232020, 0x2E2A2A, 0xFF5246, 0x170404, 0x131111},
        {"ocean", N_("Ocean"),                0x061114, 0x0E1D21, 0x16292E, 0x1F373D, 0x2DD4BF, 0x041613, 0x0B181C},
        {"gold", N_("Gold"),                  0x0F0D08, 0x1B1811, 0x262218, 0x332D21, 0xF5C542, 0x1A1405, 0x17140D},
        {"sakura", N_("Sakura"),              0x110A0F, 0x1E121A, 0x2A1A25, 0x382331, 0xFF7EB6, 0x1E0814, 0x190F16},
        {"oled", N_("Pure black (OLED)"),     0x000000, 0x0E0E10, 0x18181B, 0x242428, 0x38BDF8, 0x04121A, 0x000000},
        {"lime", N_("Citrus"),                0x0A0C09, 0x141812, 0x1E241B, 0x293124, 0xA3E635, 0x101804, 0x11140F},
    };
    return list;
}

int palette_index(const std::string &id) {
    const auto &l = palettes();
    for (size_t i = 0; i < l.size(); ++i)
        if (id == l[i].id) return static_cast<int>(i);
    return 0;
}

const Palette &find_palette(const std::string &id) { return palettes()[static_cast<size_t>(palette_index(id))]; }

uint32_t mix_rgb(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    uint32_t out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const float ca = static_cast<float>((a >> shift) & 0xFF), cb = static_cast<float>((b >> shift) & 0xFF);
        out |= static_cast<uint32_t>(std::lround(ca * t + cb * (1 - t))) << shift;
    }
    return out;
}

float relative_luminance(uint32_t rgb) {
    auto lin = [](uint32_t v) {
        const float c = static_cast<float>(v & 0xFF) / 255.0f;
        return c <= 0.03928f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * lin(rgb >> 16) + 0.7152f * lin(rgb >> 8) + 0.0722f * lin(rgb);
}

float contrast_ratio(uint32_t a, uint32_t b) {
    const float la = relative_luminance(a), lb = relative_luminance(b);
    return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
}

uint32_t accent_dim(uint32_t accent) { return mix_rgb(accent, 0x000000, 0.9f); }

namespace {
std::string hex_rgb(uint32_t rgb) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%06X", rgb & 0xFFFFFF);
    return buf;
}

// Replaces `from` ("#RRGGBB") in `s`, either case, with `to`.
void replace_colour(std::string &s, const std::string &from, const std::string &to) {
    auto lower = [](std::string x) {
        std::transform(x.begin(), x.end(), x.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return x;
    };
    const std::string needle = lower(from);
    std::string low = lower(s);
    for (size_t at = low.find(needle); at != std::string::npos; at = low.find(needle, at + to.size())) {
        s.replace(at, from.size(), to);
        low.replace(at, from.size(), to);
    }
}
}  // namespace

std::string recolor_svg(std::string svg, uint32_t accent, uint32_t dim) {
    replace_colour(svg, hex_rgb(kIconAccent), hex_rgb(accent));
    replace_colour(svg, hex_rgb(kIconAccentDim), hex_rgb(dim));
    return svg;
}

std::string recolor_svg_text(std::string svg, uint32_t text) {
    if ((text & 0xFFFFFF) == 0xFFFFFF) return svg;
    replace_colour(svg, "#FFFFFF", hex_rgb(text));
    replace_colour(svg, "#F5F5F7", hex_rgb(text));
    return svg;
}

bool icon_in_text_colour(const std::string &name) {
    auto ends = [&name](const char *suffix) {
        const std::string s = suffix;
        return name.size() >= s.size() && name.compare(name.size() - s.size(), s.size(), s) == 0;
    };
    return ends(".svg") && !ends("-dark.svg") && !ends("-accent.svg") && name != "logo-pylon.svg";
}

std::string read_theme_cache(const std::string &dir) { return read_prefs_line(dir, "theme"); }
bool write_theme_cache(const std::string &dir, const std::string &id) { return write_prefs_line(dir, "theme", id); }

const std::vector<TextColour> &text_colours() {
    // All light: each 7:1 or more on every theme's focused row, its muted shade 4.5:1 on the raised
    // colour, and on the accents' glow under glass too (tests/test_theme.cpp checks the floors).
    static const std::vector<TextColour> list = {
        //  id            name                    text      soft      muted
        {"white", N_("White"),              0xFFFFFF, 0xECECF2, 0xD4D4DE},
        {"warm", N_("Warm white"),          0xFFF4E0, 0xF0E6D3, 0xDAD0BD},
        {"cool", N_("Cool white"),          0xEAF2FF, 0xDDE6F5, 0xC5D0E2},
        {"cream", N_("Cream"),              0xFFEBC2, 0xF2DFB8, 0xDCC9A2},
        {"yellow", N_("Light yellow"),      0xFFF3A0, 0xF3E798, 0xDCD086},
        {"cyan", N_("Light cyan"),          0xD4F5FF, 0xC8E9F3, 0xB2D3DF},
        {"mint", N_("Mint"),                0xD4FAE6, 0xC8EEDA, 0xB2D8C4},
        {"lavender", N_("Lavender"),        0xE9DFFF, 0xDDD3F3, 0xC6BCDE},
    };
    return list;
}

int text_colour_index(const std::string &id) {
    const auto &l = text_colours();
    for (size_t i = 0; i < l.size(); ++i)
        if (id == l[i].id) return static_cast<int>(i);
    return 0;
}

const TextColour &find_text_colour(const std::string &id) {
    return text_colours()[static_cast<size_t>(text_colour_index(id))];
}

std::string read_text_colour_cache(const std::string &dir) { return read_prefs_line(dir, "text-colour"); }
bool write_text_colour_cache(const std::string &dir, const std::string &id) {
    return write_prefs_line(dir, "text-colour", id);
}

bool read_solid_background_cache(const std::string &dir) { return read_prefs_line(dir, "background") != "accents"; }
bool write_solid_background_cache(const std::string &dir, bool solid) {
    return write_prefs_line(dir, "background", solid ? "solid" : "accents");
}

const std::vector<FocusColour> &focus_colours() {
    // Light ones first, round the colour wheel (dark text on them, 6:1 or more), then five deep ones
    // (white text, 4.5:1 or more). tests/test_theme.cpp checks the floors.
    static const std::vector<FocusColour> list = {
        {"white", N_("White"), 0xFFFFFF},          {"silver", N_("Silver"), 0xD4D4D8},
        {"yellow", N_("Yellow"), 0xFDE047},        {"amber", N_("Amber"), 0xFBBF24},
        {"orange", N_("Orange"), 0xFB923C},        {"red", N_("Red"), 0xF87171},
        {"coral", N_("Coral"), 0xFB7185},            {"pink", N_("Pink"), 0xF472B6},
        {"fuchsia", N_("Fuchsia"), 0xE879F9},      {"purple", N_("Purple"), 0xC084FC},
        {"violet", N_("Violet"), 0xA78BFA},        {"indigo", N_("Indigo"), 0x818CF8},
        {"blue", N_("Blue"), 0x60A5FA},            {"sky", N_("Sky blue"), 0x38BDF8},
        {"aqua", N_("Aqua"), 0x22D3EE},            {"teal", N_("Teal"), 0x2DD4BF},
        {"mint", N_("Mint"), 0x34D399},      {"green", N_("Green"), 0x4ADE80},
        {"lime", N_("Lime"), 0xA3E635},            {"dark-red", N_("Dark red"), 0xDC2626},
        {"dark-orange", N_("Dark orange"), 0xC2410C}, {"dark-green", N_("Dark green"), 0x15803D},
        {"dark-blue", N_("Dark blue"), 0x2563EB},  {"dark-violet", N_("Dark violet"), 0x7C3AED},
    };
    return list;
}

int focus_colour_index(const std::string &id) {
    const auto &l = focus_colours();
    for (size_t i = 0; i < l.size(); ++i)
        if (id == l[i].id) return static_cast<int>(i);
    return 0;
}

const FocusColour &find_focus_colour(const std::string &id) {
    return focus_colours()[static_cast<size_t>(focus_colour_index(id))];
}

FocusLook focus_look(uint32_t rgb, int transparency, uint32_t under) {
    FocusLook l;
    l.rgb = rgb;
    l.opacity = 1 - clamp_focus_transparency(transparency) / 100.0f;
    l.shown = mix_rgb(rgb, under, l.opacity);
    const bool dark = contrast_ratio(l.shown, kOnFocus) >= contrast_ratio(l.shown, kOnFocusLight);
    l.on = dark ? kOnFocus : kOnFocusLight;
    l.on_soft = dark ? kOnFocusSoft : kOnFocusLightSoft;
    return l;
}

FocusChoice read_focus_cache(const std::string &dir) {
    FocusChoice f;
    const std::string line = read_prefs_line(dir, "focus");
    const size_t sp = line.find(' ');
    f.id = line.substr(0, sp);
    if (sp != std::string::npos) f.transparency = clamp_focus_transparency(std::atoi(line.c_str() + sp + 1));
    return f;
}

bool write_focus_cache(const std::string &dir, const FocusChoice &focus) {
    return write_prefs_line(dir, "focus", focus.id + " " + std::to_string(clamp_focus_transparency(focus.transparency)));
}

}  // namespace vplayer::ui
