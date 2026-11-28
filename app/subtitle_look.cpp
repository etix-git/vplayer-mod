// SPDX-License-Identifier: GPL-3.0-or-later
#include "subtitle_look.hpp"

namespace vplayer {

const std::vector<NamedColour> &subtitle_colours() {
    static const std::vector<NamedColour> list = {
        {"White", 0xFFFFFF},   {"Silver", 0xC0C0C0}, {"Gray", 0x808080},   {"Black", 0x000000},
        {"Yellow", 0xFFFF00},  {"Orange", 0xFF8A00}, {"Olive", 0x808000},  {"Lime", 0x00FF00},
        {"Green", 0x008000},   {"Aqua", 0x00FFFF},   {"Teal", 0x008080},   {"Blue", 0x0000FF},
        {"Navy", 0x000080},    {"Fuchsia", 0xFF00FF}, {"Purple", 0x800080}, {"Red", 0xFF0000},
        {"Maroon", 0x800000},
    };
    return list;
}

float subtitle_scale(int size) {
    static const float scales[] = {0.045f, 0.055f, 0.07f, 0.085f};
    return scales[size < 0 ? 0 : size > 3 ? 3 : size];
}

float outline_fraction(int outline) {
    static const float widths[] = {0.0f, 0.03f, 0.05f, 0.08f, 0.11f};
    return widths[outline < 0 ? 0 : outline > 4 ? 4 : outline];
}

}  // namespace vplayer
