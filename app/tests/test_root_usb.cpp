// SPDX-License-Identifier: GPL-3.0-or-later
// Root through Homebrew Channel, the pure parts: sharing unshared USB drives and CD/DVD discs
// (root_usb.hpp, library.hpp's drives) and Pylon in place of the TV's Media Player (default_player.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "root_usb.hpp"
#include "default_player.hpp"
#include "library.hpp"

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
    // The app's own folder, as standing in for Media Player (scripts/default-player.sh).
    CHECK_EQ(usb_mount_script("/usr/palm/applications/com.webos.app.mediadiscovery", "com.webos.app.mediadiscovery"),
             std::string("/usr/palm/applications/com.webos.app.mediadiscovery/scripts/usb-mount.sh"));
    CHECK_EQ(usb_mount_script("/media/cryptofs/apps/usr/palm/applications/com.sostk.vplayer", "com.sostk.vplayer"),
             std::string("/media/cryptofs/apps/usr/palm/applications/com.sostk.vplayer/scripts/usb-mount.sh"));
    // No folder known: the Developer Mode one.
    CHECK_EQ(usb_mount_script("", "com.sostk.vplayer"),
             std::string("/media/developer/apps/usr/palm/applications/com.sostk.vplayer/scripts/usb-mount.sh"));
}

TEST("usb_mount_jail_and_command") {
    CHECK_EQ(usb_mount_jail("com.webos.app.mediadiscovery"), std::string("/var/palm/jail/com.webos.app.mediadiscovery"));
    CHECK_EQ(usb_mount_command("/a/b.sh", "/var/palm/jail/x"), std::string("/bin/sh '/a/b.sh' '/var/palm/jail/x'"));
    // A quote would break out of the root shell's quoting: no command.
    CHECK(usb_mount_command("/a/it's/b.sh", "/var/palm/jail/x").empty());
    CHECK(usb_mount_command("/a/b.sh", "/var/palm/jail/x'y").empty());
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

TEST("parse_optical_drives") {
    // /proc/diskstats on the webOS Hub with a USB DVD drive: sr0 listed with or without a disc.
    const std::string stats =
        "   1       0 ram0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
        "   8       0 sda 120 0 9000 300 0 0 0 0 0 400 300 0 0 0 0\n"
        "   8       1 sda1 100 0 8000 250 0 0 0 0 0 350 250 0 0 0 0\n"
        "  11       1 sr1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
        "  11       0 sr0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
        " 179       0 mmcblk0 1 2 3 4 5 6 7 8 9 10 11\n";
    const auto drives = parse_optical_drives(stats);
    REQUIRE(drives.size() == 2);
    CHECK_EQ(drives[0], std::string("sr0"));
    CHECK_EQ(drives[1], std::string("sr1"));
    CHECK(parse_optical_drives("   8       0 sda 1 2 3\n").empty());
    CHECK(parse_optical_drives("").empty());
    CHECK(parse_optical_drives("garbage\n11 0 srx 0\n11 0 sr 0\n  11 0\n").empty());
}

TEST("is_disc_volume") {
    CHECK(is_disc_volume(vols({"/tmp/usb/sr0/sr0"}).front()));
    CHECK(is_disc_volume(vols({"/tmp/usb/sr1/sr1"}).front()));
    CHECK(!is_disc_volume(vols({"/tmp/usb/sda/sda1"}).front()));
    CHECK(!is_disc_volume(vols({"/tmp/usb/sdb/srx"}).front()));
    CHECK(!is_disc_volume(vols({"/media/user/sr0"}).front()));  // a desktop's mount
}

TEST("failure_is_news_once_per_drive") {
    std::set<std::string> told;
    // A drive's run fails: news once, not again while it stays plugged in.
    CHECK(failure_is_news(false, {"sr0"}, &told));
    CHECK(!failure_is_news(false, {"sr0"}, &told));
    // New partitions are news even then.
    CHECK(failure_is_news(true, {"sr0"}, &told));
    // A second drive is news; the first one still is not.
    CHECK(failure_is_news(false, {"sr0", "sr1"}, &told));
    CHECK(!failure_is_news(false, {"sr0", "sr1"}, &told));
    // Unplugged and plugged in again: news again.
    CHECK(!failure_is_news(false, {"sr1"}, &told));
    CHECK(failure_is_news(false, {"sr0", "sr1"}, &told));
    // A run that works clears it (poll): the next failure is news.
    told.clear();
    CHECK(failure_is_news(false, {"sr0"}, &told));
    // No drive and nothing new: never news.
    std::set<std::string> none;
    CHECK(!failure_is_news(false, {}, &none));
}

TEST("default_player_command") {
    CHECK_EQ(default_player_command("/media/developer/apps/usr/palm/applications/com.sostk.vplayer", true),
             std::string("setsid /bin/sh '/media/developer/apps/usr/palm/applications/com.sostk.vplayer"
                         "/scripts/default-player.sh' on </dev/null >/tmp/pylon-default-player.log 2>&1 &"));
    CHECK_EQ(default_player_command("/usr/palm/applications/com.webos.app.mediadiscovery", false),
             std::string("setsid /bin/sh '/usr/palm/applications/com.webos.app.mediadiscovery"
                         "/scripts/default-player.sh' off </dev/null >/tmp/pylon-default-player.log 2>&1 &"));
    CHECK(default_player_command("", true).empty());
    CHECK(default_player_command("/a/it's", true).empty());
}

TEST("tv_player_replaced") {
    const std::string tv = "/dev/root / squashfs ro,relatime 0 0\n"
                           "overlay /usr rw,relatime 0 0\n";
    CHECK(!tv_player_replaced(tv));
    CHECK(tv_player_replaced(tv + "pylon-default-player /usr/palm/applications/com.webos.app.mediadiscovery overlay "
                                  "ro,relatime,lowerdir=/tmp/pylon-default-player:/media/developer 0 0\n"));
    CHECK(tv_player_replaced(tv + "tmpfs /usr/palm/applications/com.webos.app.mediadiscovery tmpfs ro 0 0\n"));
    // Media Player's folder inside an app's jail is not the TV's own.
    CHECK(!tv_player_replaced(tv + "tmpfs /var/palm/jail/x/usr/palm/applications/com.webos.app.mediadiscovery tmpfs ro 0 0\n"));
    CHECK(!tv_player_replaced(""));
}

namespace {

// DB8 that records the calls: find answers with no results, or with `refuse` as the error.
struct RecordingDb8 final : wnk::storage::Db8Transport {
    std::vector<std::string> *methods;
    std::string *last_payload;
    std::string refuse;
    RecordingDb8(std::vector<std::string> *m, std::string *p, std::string r = {})
        : methods(m), last_payload(p), refuse(std::move(r)) {}
    bool call(const std::string &method, const std::string &payload, std::string *reply) override {
        methods->push_back(method);
        *last_payload = payload;
        *reply = refuse.empty() ? R"({"returnValue":true,"results":[]})"
                                : R"({"returnValue":false,"errorCode":-3963,"errorText":")" + refuse + "\"}";
        return true;
    }
};

}  // namespace

TEST("open_pylon_store_never_registers_the_kind") {
    std::vector<std::string> methods;
    std::string payload;
    auto store = open_pylon_store(std::make_unique<RecordingDb8>(&methods, &payload));
    REQUIRE(store != nullptr);
    wnk::storage::Entry e;
    CHECK(store->get("settings", &e) == wnk::storage::Status::NotFound);
    for (const auto &m : methods) CHECK(m != "putKind");  // only Pylon may register its kind
    CHECK(payload.find("\"com.sostk.vplayer.kv:1\"") != std::string::npos);
}

TEST("open_pylon_store_refused") {
    std::vector<std::string> methods;
    std::string payload;
    CHECK(open_pylon_store(std::make_unique<RecordingDb8>(&methods, &payload, "db: permission denied")) == nullptr);
    CHECK(open_pylon_store(kPylonId) == nullptr);  // Pylon under its own ID: the kit's store
}
