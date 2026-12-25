// SPDX-License-Identifier: GPL-3.0-or-later
// The Videos tab's grouping (video_library.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "video_library.hpp"

#include <string>
#include <vector>

using namespace vplayer;
using wnk::platform::FileEntry;

namespace {

FileEntry video(const std::string &path, int64_t date = 0) {
    FileEntry e;
    e.path = path;
    e.name = path.substr(path.rfind('/') + 1);
    e.kind = wnk::platform::FileKind::Video;
    e.modified_s = date;
    return e;
}

std::string parsed(const std::string &path) {
    std::string show;
    int s = 0, e = 0;
    if (!parse_episode(path, &show, &s, &e)) return "-";
    return show + "|" + std::to_string(s) + "|" + std::to_string(e);
}

}  // namespace

TEST("parse_episode") {
    CHECK_EQ(parsed("/u/The.Show.S01E02.1080p.WEB.mkv"), std::string("The Show|1|2"));
    CHECK_EQ(parsed("/u/the show - s1e10.mp4"), std::string("the show|1|10"));
    CHECK_EQ(parsed("/u/Show_Name.S02.E03.mkv"), std::string("Show Name|2|3"));
    CHECK_EQ(parsed("/u/Show 3x07 Title.avi"), std::string("Show|3|7"));
    CHECK_EQ(parsed("/u/Drama/Season 2/S02E05.mkv"), std::string("Drama|2|5"));
    CHECK_EQ(parsed("/u/Drama/S01E01.mkv"), std::string("Drama|1|1"));
    CHECK_EQ(parsed("/u/Film (2019).mkv"), std::string("-"));
    CHECK_EQ(parsed("/u/Film.1920x1080.mkv"), std::string("-"));  // a resolution, not an episode
    CHECK_EQ(parsed("/u/Jurassic.Park.1993.mkv"), std::string("-"));
    CHECK_EQ(parsed("/u/Seasons.of.Love.mkv"), std::string("-"));
    CHECK_EQ(parsed("/u/Clips/bus2e5.mp4"), std::string("-"));  // inside a word
}

TEST("group_videos") {
    const std::vector<FileEntry> files = {
        video("/u/b/Show.S01E02.mkv", 20), video("/u/a/show.s01e01.mkv", 10), video("/u/Zebra.mp4", 5),
        video("/u/Other.S01E01.mkv", 7),   video("/u/Show.S02E01.mkv", 30),   video("/u/Alpha.mkv", 1),
    };
    const auto items = group_videos(files);
    REQUIRE(items.size() == 4);  // Alpha, Other S01E01 (alone), Show (3), Zebra
    CHECK_EQ(items[0].title, std::string("Alpha"));
    CHECK(!items[1].show);
    CHECK_EQ(items[1].title, std::string("Other.S01E01"));
    CHECK(items[2].show);
    CHECK_EQ(items[2].title, std::string("Show"));
    REQUIRE(items[2].files.size() == 3);
    CHECK_EQ(items[2].files[0].name, std::string("show.s01e01.mkv"));
    CHECK_EQ(items[2].files[2].name, std::string("Show.S02E01.mkv"));
    CHECK(items[2].numbers[1] == std::make_pair(1, 2));
    CHECK_EQ(items[2].newest_s, int64_t{30});
    CHECK_EQ(items[3].title, std::string("Zebra"));
}
