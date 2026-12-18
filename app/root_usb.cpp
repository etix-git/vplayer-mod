// SPDX-License-Identifier: GPL-3.0-or-later
#include "root_usb.hpp"

#include "library.hpp"
#include "tr.hpp"

#include "wnk/app/app.hpp"
#include "wnk/log.hpp"
#include "wnk/platform/luna.hpp"
#include "wnk/platform/process.hpp"
#include "wnk/platform/system.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>

namespace vplayer {

namespace {

constexpr const char *kCat = "vplayer";
// As the pages' drive polls; with a CD/DVD drive plugged in, also the pause between two runs.
constexpr float kPollSeconds = 2;

// "sda1" for "/tmp/usb/sda/sda1".
std::string last_part(const std::string &path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string first_line(const std::string &text) {
    const size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    const size_t end = text.find_first_of("\r\n", start);
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string string_field(const nlohmann::json &j, const char *key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

}  // namespace

std::string usb_mount_script(const std::string &app_dir, const std::string &app_id) {
    const std::string dir =
        app_dir.empty() ? "/media/developer/apps/usr/palm/applications/" + app_id : app_dir;
    return dir + "/scripts/usb-mount.sh";
}

std::string usb_mount_jail(const std::string &app_id) { return "/var/palm/jail/" + app_id; }

std::string usb_mount_command(const std::string &script, const std::string &jail) {
    if (script.find('\'') != std::string::npos || jail.find('\'') != std::string::npos) return {};
    return "/bin/sh '" + script + "' '" + jail + "'";
}

std::string exec_payload(const std::string &command) { return nlohmann::json{{"command", command}}.dump(); }

ExecResult parse_exec_reply(std::string_view json) {
    ExecResult r;
    r.ok = wnk::platform::reply_ok(json, &r.why);
    const auto j = nlohmann::json::parse(json, nullptr, false);
    if (j.is_object()) {
        r.out = string_field(j, "stdoutString");
        r.err = string_field(j, "stderrString");
    }
    return r;
}

std::vector<std::string> take_new(const std::vector<wnk::platform::RemovableVolume> &unshared,
                                  std::set<std::string> *tried) {
    std::set<std::string> now;
    for (const auto &v : unshared) now.insert(v.path);
    for (auto it = tried->begin(); it != tried->end();) it = now.count(*it) != 0 ? std::next(it) : tried->erase(it);
    std::vector<std::string> fresh;
    for (const auto &v : unshared)
        if (tried->insert(v.path).second) fresh.push_back(v.path);
    return fresh;
}

bool failure_is_news(bool fresh, const std::vector<std::string> &drives, std::set<std::string> *told) {
    const std::set<std::string> now(drives.begin(), drives.end());
    for (auto it = told->begin(); it != told->end();) it = now.count(*it) != 0 ? std::next(it) : told->erase(it);
    bool news = fresh;
    for (const auto &d : drives) news = told->insert(d).second || news;
    return news;
}

ExecResult root_exec(const std::string &command, int timeout_ms) {
    const auto reply = wnk::platform::luna_call_sync(kRootExecUri, exec_payload(command), timeout_ms);
    if (reply.status != wnk::platform::LunaStatus::Ok) {
        ExecResult r;
        r.why = std::string(wnk::platform::luna_status_name(reply.status)) +
                (reply.detail.empty() ? std::string() : ": " + reply.detail);
        return r;
    }
    return parse_exec_reply(reply.payload);
}

void RootUsbShare::poll(wnk::app::Context &ctx, bool enabled, float dt) {
    if constexpr (!wnk::platform::kIsWebOS) return;
    if (!enabled) {
        tried_.clear();  // turned on again: the drives connected then are new
        told_.clear();
        drives_.clear();
        return;
    }
    since_ += dt;
    if (busy_ || since_ < kPollSeconds) return;
    since_ = 0;
    const auto fresh = take_new(unshared_volumes(tv_volumes(), media_volumes()), &tried_);
    const auto drives = optical_drives();
    if (drives != drives_) {  // the drives' runs are quiet: this says whether they happen
        std::string list;
        for (const auto &d : drives) list += (list.empty() ? "" : ", ") + d;
        list = list.empty() ? "none, the script stops" : list + ", the script runs every few seconds";
        WNK_LOGI(kCat, "root USB share: CD/DVD drives: %s", list.c_str());
        drives_ = drives;
    }
    if (fresh.empty() && drives.empty()) return;

    std::string names;
    for (const auto &p : fresh) names += (names.empty() ? "" : ", ") + last_part(p);
    for (const auto &d : drives)
        if (std::find(fresh.begin(), fresh.end(), "/tmp/usb/" + d + "/" + d) == fresh.end())
            names += (names.empty() ? "" : ", ") + d;
    const auto &launch = ctx.launch();
    const std::string command =
        usb_mount_command(usb_mount_script(launch.app_dir, launch.app_id), usb_mount_jail(launch.app_id));
    if (command.empty()) {  // a quote in the app's folder or ID: not passed to a root shell
        if (!fresh.empty())
            WNK_LOGW(kCat, "root USB share: %s not shared by the TV: skipped, a quote in the app's folder %s or ID %s",
                     names.c_str(), launch.app_dir.c_str(), launch.app_id.c_str());
        return;
    }
    // The drives' runs, every few seconds, are logged only when they do something.
    if (!fresh.empty()) WNK_LOGI(kCat, "root USB share: %s not shared by the TV: running %s", names.c_str(), command.c_str());
    busy_ = true;
    const bool queued = wnk::async::run_then_post<ExecResult>(
        ctx.pool(), ctx.dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [command](const wnk::async::CancellationToken &) { return root_exec(command); },
        [this, &ctx, names, drives, fresh = !fresh.empty()](ExecResult r) {
            busy_ = false;
            since_ = 0;  // the next look (and run, with a drive plugged in) kPollSeconds after this one
            if (r.ok) {
                told_.clear();
                const bool said = !first_line(r.out).empty() || !first_line(r.err).empty();
                if (fresh || said)
                    WNK_LOGI(kCat, "root USB share: done for %s: %s%s%s", names.c_str(),
                             said ? r.out.c_str() : "(no output)", r.err.empty() ? "" : " | stderr: ", r.err.c_str());
                return;
            }
            if (!failure_is_news(fresh, drives, &told_)) return;
            WNK_LOGW(kCat, "root USB share: failed for %s: %s | stdout: %s | stderr: %s", names.c_str(), r.why.c_str(),
                     r.out.c_str(), r.err.c_str());
            const std::string reason = first_line(r.err).empty() ? first_line(r.why) : first_line(r.err);
            const std::string text =
                tr("Could not share USB drive {names} with root: {reason}", {{"names", names}, {"reason", reason}});
            ctx.ui().toast(text, 6000);
        });
    if (!queued) busy_ = false;  // the pool is shutting down
}

}  // namespace vplayer
