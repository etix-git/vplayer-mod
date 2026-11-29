// SPDX-License-Identifier: GPL-3.0-or-later
#include "subtitle_look.hpp"

#include "tr.hpp"

namespace vplayer {

const std::vector<NamedColour> &subtitle_colours() {
    static const std::vector<NamedColour> list = {
        {N_("White"), 0xFFFFFF}, {N_("Silver"), 0xC0C0C0}, {N_("Gray"), 0x808080}, {N_("Black"), 0x000000},
        {N_("Yellow"), 0xFFFF00}, {N_("Orange"), 0xFF8A00}, {N_("Olive"), 0x808000}, {N_("Lime"), 0x00FF00},
        {N_("Green"), 0x008000}, {N_("Aqua"), 0x00FFFF}, {N_("Teal"), 0x008080}, {N_("Blue"), 0x0000FF},
        {N_("Navy"), 0x000080}, {N_("Fuchsia"), 0xFF00FF}, {N_("Purple"), 0x800080}, {N_("Red"), 0xFF0000},
        {N_("Maroon"), 0x800000},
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
