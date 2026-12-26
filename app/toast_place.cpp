// SPDX-License-Identifier: GPL-3.0-or-later
#include "toast_place.hpp"

#include "prefs_copy.hpp"

#include <algorithm>
#include <cstdlib>

namespace vplayer {

const char *toast_place_id(int place) {
    static const char *const ids[kToastPlaces] = {"default",  "bottom-centre", "bottom-left", "bottom-right",
                                                  "top-centre", "top-left",    "top-right"};
    return ids[clamp_toast_place(place)];
}

float toast_bottom_for(int place, float default_bottom, float canvas_h) {
    switch (clamp_toast_place(place)) {
        case kToastBottomCentre:
        case kToastBottomLeft:
        case kToastBottomRight:
            return kToastPill + kToastEdge;
        case kToastTopCentre:
        case kToastTopLeft:
        case kToastTopRight:
            return canvas_h - kToastEdge;
        default:
            return default_bottom;
    }
}

ToastSpan toast_span_for(int place, float canvas_w, float panel_left) {
    place = clamp_toast_place(place);
    if (place == kToastBottomLeft || place == kToastTopLeft) return {0, 1};
    if (panel_left > 0) return {0, panel_left};
    if (place == kToastBottomRight || place == kToastTopRight) return {canvas_w - 1, canvas_w};
    return {};
}

int read_toast_place_cache(const std::string &dir) {
    const std::string line = read_prefs_line(dir, "toast-place");
    char *end = nullptr;
    const long place = std::strtol(line.c_str(), &end, 10);
    return end == line.c_str() ? kToastDefault : clamp_toast_place(static_cast<int>(place));
}

bool write_toast_place_cache(const std::string &dir, int place) {
    return write_prefs_line(dir, "toast-place", std::to_string(clamp_toast_place(place)));
}

float toast_default_bottom(float bar_top, float theme_bottom) {
    return std::max(theme_bottom, bar_top + kToastEdge + kToastPill);
}

float read_bar_top_cache(const std::string &dir) {
    const std::string line = read_prefs_line(dir, "bar-top");
    char *end = nullptr;
    const float top = std::strtof(line.c_str(), &end);
    return end == line.c_str() || !(top > 0) || top > 1080 ? 0 : top;
}

bool write_bar_top_cache(const std::string &dir, float bar_top) {
    return write_prefs_line(dir, "bar-top", std::to_string(static_cast<int>(bar_top + 0.5f)));
}

}  // namespace vplayer
