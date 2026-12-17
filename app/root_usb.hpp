// SPDX-License-Identifier: GPL-3.0-or-later
//
// Sharing USB drives the TV kept out of the app's jail, on a rooted TV (Settings → "Share USB drives
// with root", off by default). When a partition the TV mounted is missing from the jail
// (library.hpp unshared_volumes, docs/USB-DRIVES.md), the app asks Homebrew Channel's root service
// (luna://org.webosbrew.hbchannel.service/exec) once to run the package's scripts/usb-mount.sh,
// which bind-mounts it into the jail. Once per partition: a failed one is not retried until it is
// plugged in again (or the setting is turned off and on). While a CD/DVD drive is plugged in, the
// same script runs again a moment after each run ends: it mounts the disc in the drive through FUSE
// (the TV's kernel reads no CD or DVD) and unmounts one that left. The kernel does not watch the
// drive and the jail has no /dev/sr0, so only the script, as root, sees a disc go in or out.
#pragma once

#include "wnk/async/async.hpp"
#include "wnk/platform/files.hpp"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace wnk::app {
class Context;
}

namespace vplayer {

// Homebrew Channel's root shell: {"command": "..."} runs through /bin/sh as root.
inline constexpr const char *kRootExecUri = "luna://org.webosbrew.hbchannel.service/exec";

// The script as root sees it, outside the jail: <app_dir>/scripts/usb-mount.sh. `app_dir` is the
// app's folder as the jailed app sees it (LaunchInfo::app_dir), the same path outside the jail:
// /media/developer/apps/usr/palm/applications/<id> (Developer Mode), /media/cryptofs/apps/... (Homebrew
// Channel), /usr/palm/applications/<id> (standing in for a system app, scripts/default-player.sh). An
// empty `app_dir` gives the Developer Mode path for `app_id`.
std::string usb_mount_script(const std::string &app_dir, const std::string &app_id);
// The app's jail, where the script mounts the drives: /var/palm/jail/<app_id>.
std::string usb_mount_jail(const std::string &app_id);
// The shell command that runs `script` for `jail` ("/bin/sh '<script>' '<jail>'": no exec bit
// needed), or empty when either holds a single quote.
std::string usb_mount_command(const std::string &script, const std::string &jail);
// {"command": command}.
std::string exec_payload(const std::string &command);

struct ExecResult {
    bool ok = false;
    std::string out;  // stdoutString
    std::string err;  // stderrString
    std::string why;  // errorText, or why the call could not be made
};
// An exec reply: {"returnValue": true, "stdoutString": ..., "stderrString": ...}, or returnValue false
// with errorText (a non-zero exit too, with the output attached).
ExecResult parse_exec_reply(std::string_view json);

// The partitions to act on now, of the `unshared` ones: those not in `tried`. `tried` keeps only the
// paths still unshared (a shared or unplugged partition leaves it, so plugging it in again counts as
// new), plus the returned ones.
std::vector<std::string> take_new(const std::vector<wnk::platform::RemovableVolume> &unshared,
                                  std::set<std::string> *tried);

// Whether a failed run is news, to log and show: for new partitions (`fresh`), or for a CD/DVD drive
// in `drives` that has not failed yet. `told`: the drives a failure was shown for; it keeps only the
// drives still plugged in, plus `drives`. A run that works clears it.
bool failure_is_news(bool fresh, const std::vector<std::string> &drives, std::set<std::string> *told);

// Blocking (a worker): runs `command` as root through Homebrew Channel.
ExecResult root_exec(const std::string &command, int timeout_ms = 30000);

// Watches for unshared partitions and CD/DVD drives (main thread, from the app's on_frame) and runs
// the script on a worker, one run at a time. Nothing off webOS.
class RootUsbShare {
 public:
    void poll(wnk::app::Context &ctx, bool enabled, float dt);

 private:
    std::set<std::string> tried_;
    std::set<std::string> told_;          // failure_is_news
    std::vector<std::string> drives_;     // the CD/DVD drives last seen, to log a change
    bool busy_ = false;
    float since_ = 0;
    wnk::async::Lifetime lifetime_;
};

}  // namespace vplayer
