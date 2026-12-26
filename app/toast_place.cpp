// SPDX-License-Identifier: GPL-3.0-or-later
#include "toast_place.hpp"

#include <cstdio>
#include <algorithm>
#include <fstream>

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
    if (dir.empty()) return kToastDefault;
    std::ifstream f(dir + "/toast-place");
    int place = kToastDefault;
    if (!f || !(f >> place)) return kToastDefault;
    return clamp_toast_place(place);
}

bool write_toast_place_cache(const std::string &dir, int place) {
    if (dir.empty()) return false;
    const std::string path = dir + "/toast-place", tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << clamp_toast_place(place) << '\n';
        if (!f.flush()) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

float toast_default_bottom(float bar_top, float theme_bottom) {
    return std::max(theme_bottom, bar_top + kToastEdge + kToastPill);
}

float read_bar_top_cache(const std::string &dir) {
    if (dir.empty()) return 0;
    std::ifstream f(dir + "/bar-top");
    float top = 0;
    if (!f || !(f >> top) || !(top > 0) || top > 1080) return 0;
    return top;
}

bool write_bar_top_cache(const std::string &dir, float bar_top) {
    if (dir.empty()) return false;
    const std::string path = dir + "/bar-top", tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << static_cast<int>(bar_top + 0.5f) << '\n';
        if (!f.flush()) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}  // namespace vplayer
