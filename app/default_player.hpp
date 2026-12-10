// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings → ROOT → "Open Pylon instead of the TV's Media Player", on a rooted TV with Homebrew
// Channel: the package's scripts/default-player.sh, run as root (root_usb.hpp root_exec).
// "on" also leaves an entry in Homebrew Channel's init.d, so the TV's start turns it on again; "off"
// removes it. The script restarts SAM, which closes every app, Pylon too, and opens Pylon again. So
// it runs in the background, its output in kDefaultPlayerLog, and Pylon logs that file at its next start.
// Under Media Player's ID, Pylon keeps using its own settings, history and playlists: the script
// lets that ID into Pylon's DB8 kind, and open_pylon_store opens it.
#pragma once

#include "wnk/storage/kv.hpp"

#include <memory>
#include <string>

namespace vplayer {

inline constexpr const char *kPylonId = "com.sostk.vplayer";
inline constexpr const char *kTvPlayerId = "com.webos.app.mediadiscovery";
inline constexpr const char *kDefaultPlayerLog = "/tmp/pylon-default-player.log";

// The root shell command that runs the script from `app_dir` with "on" or "off" in the background:
// setsid /bin/sh '<app_dir>/scripts/default-player.sh' on </dev/null >kDefaultPlayerLog 2>&1 &
// Empty when `app_dir` holds a single quote.
std::string default_player_command(const std::string &app_dir, bool on);

// Whether something is mounted over Media Player's folder, from the TV's mount table (/proc/1/mounts).
bool tv_player_replaced(const std::string &mounts);

// Pylon's own key/value store (DB8 kind com.sostk.vplayer.kv:1) when Pylon runs under another ID
// (`app_id`, standing in for Media Player) and DB8 lets that ID in; nullptr otherwise: the kit's store
// is the one then. Blocking (one DB8 call). The kind is Pylon's, so it is never registered from here
// (DB8 lets only the owner do that) and nothing of it is deleted.
std::unique_ptr<wnk::storage::KeyValueStore> open_pylon_store(const std::string &app_id);
// The same through `transport`, for any app ID (tests).
std::unique_ptr<wnk::storage::KeyValueStore> open_pylon_store(std::unique_ptr<wnk::storage::Db8Transport> transport);

}  // namespace vplayer
