// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Videos tab's library: every video on the drives, a series' episodes grouped as one show, the
// rest (films, clips) each on its own. An episode is a file whose name says so: "Show.Name.S01E02",
// "Show Name - s1e2", "Show 1x02"; the show is the name before that, or, when the name holds only
// the episode ("S01E02.mkv"), its folder (above a "Season 1" folder). Two episodes make a show; a
// lone one stays a video. Names only: tags are not read. Pure, tested on the host.
#pragma once

#include "wnk/platform/files.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vplayer {

// The show, season and episode in `path`'s file name (and folders); false for a name without one.
bool parse_episode(const std::string &path, std::string *show, int *season, int *episode);

struct VideoItem {
    std::string title;  // the show's name, or the video's (display_name)
    bool show = false;  // a series' episodes, in season and episode order
    std::vector<wnk::platform::FileEntry> files;  // one for a video
    std::vector<std::pair<int, int>> numbers;     // a show's (season, episode) per file
    int64_t newest_s = 0;  // the newest file's date: the item's date for sorting
};

// `files`: the videos from scan_files. Shows and videos together, by title (natural order).
std::vector<VideoItem> group_videos(const std::vector<wnk::platform::FileEntry> &files);

}  // namespace vplayer
