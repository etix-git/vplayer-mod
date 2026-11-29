// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock_look.hpp"

#include <cstdio>
#include <cstdlib>

namespace vplayer {

float clock_scale(int size) {
    static const float scales[] = {0.026f, 0.034f, 0.045f, 0.06f, 0.08f};
    return scales[size < 0 ? 0 : size > 4 ? 4 : size];
}

const std::vector<int> &clock_margins() {
    static const std::vector<int> list = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
    return list;
}

int nearest_index(const std::vector<int> &list, int px) {
    size_t best = 0;
    for (size_t i = 1; i < list.size(); ++i)
        if (std::abs(list[i] - px) < std::abs(list[best] - px)) best = i;
    return static_cast<int>(best);
}

int clock_margin_index(int px) { return nearest_index(clock_margins(), px); }

float ui_clock_px(int size) {
    static const float sizes[] = {26, 32, 40};
    return sizes[size < 0 ? 0 : size > 2 ? 2 : size];
}

const std::vector<int> &ui_clock_side_margins() {
    static const std::vector<int> list = {4, 8, 16, 32, 48, 64, 96, 128};
    return list;
}

const std::vector<int> &ui_clock_edge_margins() {
    static const std::vector<int> list = {4, 8, 12, 16, 20};
    return list;
}

float ui_clock_baseline(bool bottom, int margin_y, float cap_h, float screen_h) {
    constexpr float kBand = 56;  // the screens' free band, at the top and the bottom
    const float m = static_cast<float>(margin_y < kUiClockMinMargin ? kUiClockMinMargin : margin_y);
    if (bottom) {
        const float want = screen_h - m;
        const float limit = screen_h - kBand + 12 + cap_h;  // the digits' top 12 px below the page
        return want > limit ? want : limit;
    }
    const float want = m + cap_h;
    const float limit = kBand - 10;  // 10 px above the top bar
    return want < limit ? want : limit;
}

std::string format_clock(int hour, int minute, bool leading_zero, bool ampm) {
    hour = ((hour % 24) + 24) % 24;
    minute = ((minute % 60) + 60) % 60;
    int shown = hour;
    if (ampm) shown = hour % 12 == 0 ? 12 : hour % 12;
    char buf[16];
    std::snprintf(buf, sizeof buf, leading_zero ? "%02d:%02d" : "%d:%02d", shown, minute);
    std::string out = buf;
    if (ampm) out += hour < 12 ? " AM" : " PM";
    return out;
}

}  // namespace vplayer
