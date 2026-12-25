// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/palette.hpp"

#include "tr.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace vplayer::ui {

const std::vector<Palette> &palettes() {
    // Each accent stands 6:1 or more on its background, its text 6:1 or more on it; the muted text
    // 5.9:1 or more on the raised colour (tests/test_theme.cpp checks the floors).
    static const std::vector<Palette> list = {
        //  id          name                          background surface   raised    focused   accent    on accent panel
        {"graphite", N_("Graphite"),          0x0B0B0F, 0x17171F, 0x22222C, 0x2B2B37, 0xFF8A00, 0x121212, 0x121216},
        {"midnight", N_("Midnight"),          0x090D16, 0x121928, 0x1B2438, 0x26324B, 0x4DA3FF, 0x0A1220, 0x0E1524},
        {"emerald", N_("Emerald"),            0x07100C, 0x101C16, 0x182920, 0x22382C, 0x34D399, 0x06140D, 0x0C1712},
        {"amethyst", N_("Amethyst"),          0x0D0A14, 0x181325, 0x221B33, 0x2E2544, 0xB98CFF, 0x140A24, 0x141020},
        {"crimson", N_("Crimson"),            0x110A0B, 0x1D1214, 0x291A1D, 0x372428, 0xFF5A67, 0x1A0608, 0x180F11},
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

std::string read_theme_cache(const std::string &dir) {
    if (dir.empty()) return {};
    std::ifstream f(dir + "/theme");
    std::string id;
    if (!f || !std::getline(f, id)) return {};
    while (!id.empty() && (id.back() == '\r' || id.back() == ' ' || id.back() == '\t')) id.pop_back();
    return id;
}

bool write_theme_cache(const std::string &dir, const std::string &id) {
    if (dir.empty()) return false;
    const std::string path = dir + "/theme", tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << id << '\n';
        if (!f.flush()) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}  // namespace vplayer::ui
