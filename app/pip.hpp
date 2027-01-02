// SPDX-License-Identifier: GPL-3.0-or-later
// Picture in picture: the player in a box in a corner of the 1920x1080 screen, over the app below; the
// player panel's Video tab picks the corner and the size (AppSettings pip_corner, pip_size). From the
// player's control bar, or from the start with the launch parameter {"play": ..., "pip": true}. The
// window is then a floating one that asks for no focus, and only the box takes the pointer: hints of
// Pylon's own SDL-webOS (third_party/SDL-webOS, branch pylon), which also makes the shell surface anew
// when a hidden window shows again, so that a card can become one.
#pragma once

#include "wnk/geometry.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vplayer::pip {

// The window type for picture in picture: floating (AirPlay's small window) passes the pointer outside
// the input region to the app below and, unlike an overlay, is not closed 2 minutes after the last key.
// Launched so, the app manager's splash would cover the screen (the surface manager closes it for a
// card only): the launch call needs "noSplash": true.
inline constexpr const char *kWindowType = "_WEBOS_WINDOW_TYPE_FLOATING";

// The launch parameters' "pip": true: the window's type, kWindowType or what "windowType" asks
// ("overlay", "popup", ...); nullopt without it.
std::optional<std::string> window_type(const std::string &params_json);

// The box for a corner (ClockLook::Corner's order: top-left, top-right, bottom-left, bottom-right) and a
// size (0 XS … 4 XL, 2 M: 640x360), 16:9, kMargin from the screen's edges. Out-of-range values are clamped.
inline constexpr int kMargin = 48;
wnk::Rect box(int corner, int size);

// "x,y,w,h", as SDL_WEBOS_INPUT_REGION takes it.
std::string region(const wnk::Rect &box);

// KIT-GAP(resource-taken): the media server took the sound or the picture from Pylon's pipeline (another app's
// media, or Pylon's own next pipeline), or gave them back when that app stopped. The kit only logs these, as the
// Starfish lines "event type=10002 num=0 {...,"code":16}" and "event type=10001 num=0 {...}" (its ResourceLost
// comes from NDL only), so a log sink reads them (main.cpp). serviceType "audio": the sound, "all": the picture too.
struct MediaChange {
    bool taken = false;    // else given back
    bool picture = false;  // the picture too
};
std::optional<MediaChange> media_change(std::string_view category, std::string_view message);

// Settings → Root → Survival mode: the package's scripts/survival-mode.sh, run as root (root_usb.hpp root_exec),
// puts Pylon in the memory manager's input lists, so that another app's start closes other apps before it
// (the box, too), and Media Player's ID while Pylon opens instead of it (`tv_player`). The script does the
// copy and its mount, and nothing when it is that way already; its mount is gone when the TV restarts:
// Pylon runs "on" again at start while the setting is on.
// "/bin/sh '<app_dir>/scripts/survival-mode.sh' on <ids>", or "off" with no `ids`; empty when `app_dir` is
// empty or holds a quote.
std::string survival_command(const std::string &app_dir, const std::vector<std::string> &ids);

}  // namespace vplayer::pip
