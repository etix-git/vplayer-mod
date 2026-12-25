// SPDX-License-Identifier: GPL-3.0-or-later
// Small library helpers (library.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "library.hpp"
#include "player/playback.hpp"

#include <ctime>
#include <string>
#include <vector>

using namespace vplayer;

TEST("parse_clock") {
    CHECK_EQ(parse_clock("1:23:45"), int64_t{5'025'000});
    CHECK_EQ(parse_clock("83:10"), int64_t{4'990'000});
    CHECK_EQ(parse_clock("95"), int64_t{95'000});
    CHECK_EQ(parse_clock(" 1.02.03 "), int64_t{3'723'000});
    CHECK_EQ(parse_clock("0:00"), int64_t{0});
    CHECK_EQ(parse_clock("1:75"), int64_t{-1});
    CHECK_EQ(parse_clock("1:2:3:4"), int64_t{-1});
    CHECK_EQ(parse_clock("abc"), int64_t{-1});
    CHECK_EQ(parse_clock(""), int64_t{-1});
}

TEST("clock_text") {
    CHECK_EQ(clock_text(5'025'000), std::string("1:23:45"));
    CHECK_EQ(clock_text(65'000), std::string("1:05"));
    CHECK_EQ(clock_text(-5), std::string("0:00"));
}

TEST("display_name") {
    CHECK_EQ(display_name("Film (2025).mkv"), std::string("Film (2025)"));
    CHECK_EQ(display_name("Show.S01E03.1080p.mkv"), std::string("Show.S01E03.1080p"));
    CHECK_EQ(display_name("Disc.iso"), std::string("Disc"));
    CHECK_EQ(display_name("Film"), std::string("Film"));
    CHECK_EQ(display_name(".hidden"), std::string(".hidden"));
    CHECK_EQ(display_name("Film."), std::string("Film."));
    // Titles with a dot that starts no extension (Lampa's episode names, DLNA titles): as they are.
    CHECK_EQ(display_name("Mr. Robot"), std::string("Mr. Robot"));
    CHECK_EQ(display_name("1. Pilot"), std::string("1. Pilot"));
    CHECK_EQ(display_name("Show.S01E03"), std::string("Show.S01E03"));
    CHECK_EQ(display_name("\xD0\xA1\xD0\xB5\xD1\x80\xD0\xB8\xD1\x8F 3. \xD0\x9F\xD0\xB8\xD0\xBB\xD0\xBE\xD1\x82"),
             std::string("\xD0\xA1\xD0\xB5\xD1\x80\xD0\xB8\xD1\x8F 3. \xD0\x9F\xD0\xB8\xD0\xBB\xD0\xBE\xD1\x82"));
}

TEST("disc folders and images") {
    using wnk::platform::FileEntry;
    using wnk::platform::FileKind;
    FileEntry ts;
    ts.name = "VIDEO_TS";
    ts.kind = FileKind::Folder;
    FileEntry other;
    other.name = "Extras";
    other.kind = FileKind::Folder;
    CHECK_EQ(vplayer::disc_folder_mrl("/usb/Film", {other, ts}), std::string("dvd:///usb/Film"));
    FileEntry bd;
    bd.name = "bdmv";
    bd.kind = FileKind::Folder;
    CHECK_EQ(vplayer::disc_folder_mrl("/usb/Film", {bd}), std::string("bluray:///usb/Film"));
    FileEntry file;
    file.name = "VIDEO_TS";  // a file of that name is not a disc
    file.kind = FileKind::Other;
    CHECK(vplayer::disc_folder_mrl("/usb/Film", {file, other}).empty());
    CHECK_EQ(vplayer::disc_folder_kind("dvd:///usb/Film"), std::string("DVD"));
    CHECK_EQ(vplayer::disc_folder_kind("bluray:///usb/Film"), std::string("BD"));
    CHECK(vplayer::disc_folder_kind("/usb/Film.iso").empty());
    FileEntry iso;
    iso.name = "Film.iso";
    iso.kind = FileKind::Other;
    CHECK(vplayer::is_disc(iso));
    FileEntry folder;
    folder.name = "Film";
    folder.path = "dvd:///usb/Film";
    folder.kind = FileKind::Video;
    CHECK(vplayer::is_disc(folder));
    CHECK(!vplayer::is_disc(other));
}

TEST("audio effects: the filters they need") {
    vplayer::AudioEffects fx;
    CHECK(fx.filter_chain().empty());
    CHECK(!fx.active());
    fx.compressor = true;
    fx.pitch = -3;
    CHECK_EQ(fx.filter_chain(), std::string("compressor:scaletempo_pitch"));
    fx.normalize = fx.spatializer = true;
    CHECK_EQ(fx.filter_chain(), std::string("normvol:compressor:spatializer:scaletempo_pitch"));
    CHECK(fx.active());
    vplayer::AudioEffects other = fx;
    other.pitch = 2;
    CHECK(other != fx);
}

namespace {
wnk::platform::FileEntry entry(const std::string &name, wnk::platform::FileKind kind, int64_t modified_s) {
    wnk::platform::FileEntry e;
    e.name = name;
    e.path = "/usb/" + name;
    e.kind = kind;
    e.modified_s = modified_s;
    return e;
}

std::string names(const std::vector<wnk::platform::FileEntry> &v) {
    std::string out;
    for (const auto &e : v) out += (out.empty() ? "" : ",") + e.name;
    return out;
}
}  // namespace

TEST("sort_files") {
    using wnk::platform::FileKind;
    const std::vector<wnk::platform::FileEntry> base = {
        entry("b.mkv", FileKind::Video, 300),   entry("Film 10.mkv", FileKind::Video, 100),
        entry("Zeta", FileKind::Folder, 900),   entry("Film 2.mkv", FileKind::Video, 100),
        entry("Alpha", FileKind::Folder, 50),   entry("undated.mkv", FileKind::Video, 0),
        entry("a.mkv", FileKind::Video, 500),
    };
    auto v = base;
    sort_files(&v, SortMode::Name);  // folders first, natural order
    CHECK_EQ(names(v), std::string("Alpha,Zeta,a.mkv,b.mkv,Film 2.mkv,Film 10.mkv,undated.mkv"));
    v = base;
    sort_files(&v, SortMode::Newest);  // folders by date too, ties by name, undated last
    CHECK_EQ(names(v), std::string("Zeta,Alpha,a.mkv,b.mkv,Film 2.mkv,Film 10.mkv,undated.mkv"));
    v = base;
    sort_files(&v, SortMode::Oldest);
    CHECK_EQ(names(v), std::string("Alpha,Zeta,Film 2.mkv,Film 10.mkv,b.mkv,a.mkv,undated.mkv"));
    CHECK(has_dates(base));
    CHECK(has_dates({entry("Folder", FileKind::Folder, 900), entry("x.mkv", FileKind::Video, 0)}));  // folders count
    CHECK(!has_dates({entry("Folder", FileKind::Folder, 0), entry("x.mkv", FileKind::Video, 0)}));
    CHECK(!has_dates({}));
}

TEST("date_text") {
    // Noon local time on 12 March 2026, as the reference "now".
    std::tm t{};
    t.tm_year = 2026 - 1900;
    t.tm_mon = 2;
    t.tm_mday = 12;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    const int64_t now = static_cast<int64_t>(std::mktime(&t));
    CHECK_EQ(date_text(now - 3600, now), std::string("Today"));
    CHECK_EQ(date_text(now - 86400, now), std::string("Yesterday"));
    CHECK_EQ(date_text(now - 3 * 86400, now), std::string("9 Mar 2026"));
    CHECK_EQ(date_text(now - 400 * 86400, now).substr(date_text(now - 400 * 86400, now).size() - 4), std::string("2025"));
    CHECK(date_text(0, now).empty());
}

TEST("unshared_volumes: partitions the TV mounted but kept out of the app's jail") {
    using wnk::platform::parse_removable_volumes;
    // The TV's own table (/proc/1/mounts), as on an OLED65C1 (webOS 6.5.3) with two disks: sda with
    // two partitions (the exFAT one as the TV mounted it there, root only), sdb with one. The TV
    // copied only sdb1 into the app's jail.
    const std::string tv_table =
        "tmpfs /tmp tmpfs rw,relatime 0 0\n"
        "/dev/sda1 /tmp/usb/sda/sda1 exfat rw,noatime,nodiratime,fmask=0022,dmask=0022,allow_utime=177777,"
        "iocharset=utf8,errors=remount-ro 0 0\n"
        "/dev/sda2 /tmp/usb/sda/sda2 tntfs rw,relatime,uid=0,gid=5000,umask=0002 0 0\n"
        "/dev/sdb1 /tmp/usb/sdb/sdb1 tfat rw,relatime,uid=0,gid=5000,umask=0002 0 0\n"
        "tmpfs /var/palm/jail/com.sostk.vplayer/tmp tmpfs rw,relatime 0 0\n"
        "/dev/sdb1 /var/palm/jail/com.sostk.vplayer/tmp/usb/sdb/sdb1 tfat rw,relatime 0 0\n";
    // The same mounts from inside the jail (/proc/self/mounts): only the copy.
    const std::string jail_table =
        "tmpfs /tmp tmpfs rw,relatime 0 0\n"
        "/dev/sdb1 /tmp/usb/sdb/sdb1 tfat rw,relatime 0 0\n";
    const auto tv = parse_removable_volumes(tv_table, true);
    CHECK_EQ(tv.size(), size_t{3});  // the jail's copy is not counted again
    const auto visible = parse_removable_volumes(jail_table, true);
    const auto u = unshared_volumes(tv, visible);
    CHECK_EQ(u.size(), size_t{2});
    CHECK_EQ(u[0].path, std::string("/tmp/usb/sda/sda1"));
    CHECK_EQ(u[1].path, std::string("/tmp/usb/sda/sda2"));
    CHECK_EQ(unshared_title(u), std::string("2 USB drives are connected"));
    CHECK_EQ(unshared_names(u), std::string("sda1, sda2"));
    CHECK_EQ(unshared_text(u),
             std::string("2 USB drives are connected (sda1, sda2), but the TV did not share them with apps"));
    CHECK_EQ(unshared_hint(u), std::string("A rooted TV can share them: turn on Settings → Share USB drives with root."));

    // Shared by a script (a copy of each partition in the jail): nothing is left.
    CHECK(unshared_volumes(tv, tv).empty());
    // Nothing plugged in, or off the TV.
    CHECK(unshared_volumes({}, visible).empty());
}

TEST("unshared texts: one partition, three on two disks") {
    auto vol = [](const std::string &path) {
        wnk::platform::RemovableVolume v;
        v.path = path;
        return v;
    };
    const std::vector<wnk::platform::RemovableVolume> one = {vol("/tmp/usb/sda/sda1")};
    CHECK_EQ(unshared_title(one), std::string("USB drive sda1 is connected"));
    CHECK_EQ(unshared_text(one), std::string("USB drive sda1 is connected, but the TV did not share it with apps"));
    CHECK_EQ(unshared_hint(one), std::string("A rooted TV can share it: turn on Settings → Share USB drives with root."));

    const std::vector<wnk::platform::RemovableVolume> three = {vol("/tmp/usb/sda/sda1"), vol("/tmp/usb/sda/sda2"),
                                                               vol("/tmp/usb/sdb/sdb1")};
    CHECK_EQ(unshared_title(three), std::string("3 USB drives are connected"));
    CHECK_EQ(unshared_text(three),
             std::string("3 USB drives are connected (sda1, sda2, sdb1), but the TV did not share them with apps"));
    CHECK(unshared_text({}).empty());
}
