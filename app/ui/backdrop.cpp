// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/backdrop.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace vplayer::ui {

namespace {

// Where the glows are, the same in every theme (the colours are the theme's).
constexpr Glow kPlaces[3] = {
    {0.80f, 0.10f, 1.00f, 0.85f, 0},  // top right, the largest
    {0.14f, 1.08f, 1.05f, 0.75f, 0},  // bottom left
    {0.52f, 0.60f, 0.62f, 0.42f, 0},  // faint, between them
};

struct ThemeGlows {
    const char *id;
    uint32_t rgb[3];
};

// As bright as the floors allow, with a margin (app/tools/backdrop-tune.py finds them).
constexpr ThemeGlows kGlows[] = {
    {"graphite", {0x5A2B06, 0x371229, 0x1F130C}},  // amber, plum
    {"midnight", {0x142E84, 0x32176F, 0x0E1B4C}},  // blue, violet
    {"indigo", {0x212A8A, 0x113483, 0x16185B}},    // indigo, cobalt, deep blue
    {"emerald", {0x083B28, 0x062932, 0x061D15}},   // green, teal
    {"amethyst", {0x441E86, 0x69175B, 0x201243}},  // violet, magenta
    {"crimson", {0x75151E, 0x44113D, 0x310C14}},   // red, wine
    {"scarlet", {0x7E110E, 0x57080D, 0x55120A}},   // red, dark red, ember
    {"ocean", {0x063937, 0x0C214D, 0x051A1D}},     // teal, blue
    {"gold", {0x443204, 0x3B1807, 0x1F1804}},      // gold, rust
    {"sakura", {0x661A3B, 0x3A175C, 0x250D1A}},    // pink, violet
    {"oled", {0x0C436B, 0x201354, 0x071C2C}},      // sky, indigo
    {"lime", {0x293B07, 0x073224, 0x131B06}},      // lime, green
};

constexpr float kAspect = 16.0f / 9.0f;

float channel(uint32_t rgb, int shift) { return static_cast<float>((rgb >> shift) & 0xFF) / 255.0f; }

// The colour at (x, y), as 0..1 channels.
void colour_at(const Palette &p, const std::array<Glow, 3> &g, float x, float y, float out[3]) {
    for (int c = 0; c < 3; ++c) out[c] = channel(p.background, 16 - 8 * c);
    for (const Glow &gl : g) {
        if (gl.rgb == 0) continue;
        const float dx = (x - gl.x) * kAspect / gl.rx, dy = (y - gl.y) / gl.ry;
        const float t2 = dx * dx + dy * dy;
        if (t2 >= 1) continue;
        const float f = (1 - t2) * (1 - t2);
        for (int c = 0; c < 3; ++c) out[c] = 1 - (1 - out[c]) * (1 - channel(gl.rgb, 16 - 8 * c) * f);  // screen
    }
}

uint32_t pack(const float c[3]) {
    uint32_t out = 0;
    for (int i = 0; i < 3; ++i)
        out |= static_cast<uint32_t>(std::lround(std::clamp(c[i], 0.0f, 1.0f) * 255)) << (16 - 8 * i);
    return out;
}

// A level of noise, -0.5..0.5, the same for a pixel every time.
float dither(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFF) / 65536.0f - 0.5f;
}

}  // namespace

const std::array<Glow, 3> &glows(const Palette &p) {
    static std::array<std::array<Glow, 3>, sizeof kGlows / sizeof *kGlows> made = [] {
        std::array<std::array<Glow, 3>, sizeof kGlows / sizeof *kGlows> out{};
        for (size_t t = 0; t < out.size(); ++t)
            for (size_t i = 0; i < 3; ++i) {
                out[t][i] = kPlaces[i];
                out[t][i].rgb = kGlows[t].rgb[i];
            }
        return out;
    }();
    static const std::array<Glow, 3> none = {kPlaces[0], kPlaces[1], kPlaces[2]};  // all black
    for (size_t t = 0; t < made.size(); ++t)
        if (std::strcmp(kGlows[t].id, p.id) == 0) return made[t];
    return none;
}

std::vector<uint8_t> render_backdrop(const Palette &p, int w, int h) {
    std::vector<uint8_t> rgba(static_cast<size_t>(std::max(w, 0)) * static_cast<size_t>(std::max(h, 0)) * 4);
    const auto &g = glows(p);
    for (int y = 0; y < h; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
        for (int x = 0; x < w; ++x) {
            float c[3];
            colour_at(p, g, (static_cast<float>(x) + 0.5f) / static_cast<float>(w), fy, c);
            const float n = dither(x, y);
            uint8_t *px = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4];
            for (int i = 0; i < 3; ++i)
                px[i] = static_cast<uint8_t>(std::clamp(std::lround(c[i] * 255 + n), 0L, 255L));
            px[3] = 255;
        }
    }
    return rgba;
}

uint32_t backdrop_at(const Palette &p, float x, float y) {
    float c[3];
    colour_at(p, glows(p), x, y, c);
    return pack(c);
}

uint32_t backdrop_peak(const Palette &p) {
    uint32_t best = p.background;
    for (int j = 0; j <= 36; ++j)
        for (int i = 0; i <= 64; ++i) {
            const uint32_t c = backdrop_at(p, static_cast<float>(i) / 64, static_cast<float>(j) / 36);
            if (relative_luminance(c) > relative_luminance(best)) best = c;
        }
    return best;
}

}  // namespace vplayer::ui
