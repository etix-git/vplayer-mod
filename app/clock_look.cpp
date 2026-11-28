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

int clock_margin_index(int px) {
    const auto &list = clock_margins();
    size_t best = 0;
    for (size_t i = 1; i < list.size(); ++i)
        if (std::abs(list[i] - px) < std::abs(list[best] - px)) best = i;
    return static_cast<int>(best);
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
