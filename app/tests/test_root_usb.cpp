// SPDX-License-Identifier: GPL-3.0-or-later
// Sharing unshared USB drives through Homebrew Channel (root_usb.hpp): the pure parts.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "root_usb.hpp"

#include <nlohmann/json.hpp>

#include <set>
#include <string>
#include <vector>

using namespace vplayer;

namespace {

std::vector<wnk::platform::RemovableVolume> vols(const std::vector<std::string> &paths) {
    std::vector<wnk::platform::RemovableVolume> out;
    for (const auto &p : paths) {
        wnk::platform::RemovableVolume v;
        v.path = p;
        out.push_back(v);
    }
    return out;
}

}  // namespace

TEST("usb_mount_script_path") {
    CHECK_EQ(usb_mount_script("com.sostk.vplayer"),
             std::string("/media/developer/apps/usr/palm/applications/com.sostk.vplayer/scripts/usb-mount.sh"));
    CHECK_EQ(usb_mount_command("/a/b.sh"), std::string("/bin/sh '/a/b.sh'"));
}

TEST("exec_payload_is_json") {
    const auto j = nlohmann::json::parse(exec_payload("/bin/sh '/x \"y\".sh'"));
    CHECK(j.is_object());
    CHECK_EQ(j["command"].get<std::string>(), std::string("/bin/sh '/x \"y\".sh'"));
}

TEST("parse_exec_reply_success") {
    const auto r = parse_exec_reply(
        R"({"returnValue":true,"stdoutString":"shared /tmp/usb/sda/sda1\n","stdoutBytes":"","stderrString":"","stderrBytes":""})");
    CHECK(r.ok);
    CHECK_EQ(r.out, std::string("shared /tmp/usb/sda/sda1\n"));
    CHECK(r.err.empty());
}

TEST("parse_exec_reply_failure") {
    const auto r = parse_exec_reply(
        R"({"returnValue":false,"errorText":"Command failed: /bin/sh x","stdoutString":"","stderrString":"could not mount\n"})");
    CHECK(!r.ok);
    CHECK_EQ(r.why, std::string("Command failed: /bin/sh x"));
    CHECK_EQ(r.err, std::string("could not mount\n"));
    const auto bare = parse_exec_reply(R"({"returnValue":false,"errorText":"missing \"command\""})");
    CHECK(!bare.ok);
    CHECK(bare.out.empty());
    const auto garbage = parse_exec_reply("not json");
    CHECK(!garbage.ok);
    CHECK(!garbage.why.empty());
}

TEST("take_new_once_per_partition") {
    std::set<std::string> tried;
    // First seen: acted on.
    auto fresh = take_new(vols({"/tmp/usb/sda/sda1"}), &tried);
    CHECK_EQ(fresh.size(), size_t{1});
    CHECK_EQ(fresh[0], std::string("/tmp/usb/sda/sda1"));
    // Still unshared (the script failed): not again.
    CHECK(take_new(vols({"/tmp/usb/sda/sda1"}), &tried).empty());
    // Another one appears: only it.
    fresh = take_new(vols({"/tmp/usb/sda/sda1", "/tmp/usb/sdb/sdb1"}), &tried);
    CHECK_EQ(fresh.size(), size_t{1});
    CHECK_EQ(fresh[0], std::string("/tmp/usb/sdb/sdb1"));
    // Both shared now (or unplugged): forgotten.
    CHECK(take_new({}, &tried).empty());
    CHECK(tried.empty());
    // Plugged in again: acted on again.
    fresh = take_new(vols({"/tmp/usb/sda/sda1"}), &tried);
    CHECK_EQ(fresh.size(), size_t{1});
}
