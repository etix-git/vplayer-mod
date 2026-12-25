// SPDX-License-Identifier: GPL-3.0-or-later
// The player's queue (play_queue.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "play_queue.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace vplayer;
using wnk::platform::FileEntry;

namespace {

std::vector<FileEntry> files(const std::string &names) {
    std::vector<FileEntry> out;
    for (const char c : names) {
        FileEntry e;
        e.name = std::string(1, c);
        e.path = "/f/" + e.name;
        e.kind = wnk::platform::FileKind::Video;
        out.push_back(e);
    }
    return out;
}

std::string names(const PlayQueue &q) {
    std::string s;
    for (size_t i = 0; i < q.size(); ++i) s += q.at(i).name;
    return s;
}

}  // namespace

TEST("steps") {
    PlayQueue q(files("abc"), 9);  // clamped
    CHECK_EQ(q.index(), size_t{2});
    CHECK(!q.has_next());
    CHECK(!q.step(+1));
    CHECK(q.step(-1));
    CHECK_EQ(q.current().name, std::string("b"));
    CHECK(q.go_to(0));
    CHECK(!q.has_previous());
    CHECK(!q.go_to(3));
    CHECK(PlayQueue().empty());
}

TEST("play_next_and_move") {
    PlayQueue q(files("abcde"), 1);  // b plays
    CHECK(q.play_next(4));
    CHECK_EQ(names(q), std::string("abecd"));
    CHECK_EQ(q.current().name, std::string("b"));
    CHECK(q.play_next(0));  // from before the playing file
    CHECK_EQ(names(q), std::string("baecd"));
    CHECK_EQ(q.index(), size_t{0});
    CHECK(!q.play_next(0));  // the playing file
    CHECK(q.move(0, +1));    // the playing file moves; its place follows
    CHECK_EQ(names(q), std::string("abecd"));
    CHECK_EQ(q.index(), size_t{1});
    CHECK(q.move(0, +1));    // a file swaps with the playing one
    CHECK_EQ(q.index(), size_t{0});
    CHECK(!q.move(0, -1));
    CHECK(!q.move(4, +1));
}

TEST("remove_and_add") {
    PlayQueue q(files("abcd"), 2);  // c plays
    CHECK(!q.remove(2));
    CHECK(q.remove(0));
    CHECK_EQ(names(q), std::string("bcd"));
    CHECK_EQ(q.current().name, std::string("c"));
    q.insert_next(files("x")[0]);
    q.append(files("y")[0]);
    CHECK_EQ(names(q), std::string("bcxdy"));
    PlayQueue e;
    e.insert_next(files("z")[0]);
    CHECK_EQ(e.current().name, std::string("z"));
}

TEST("shuffle_and_back") {
    PlayQueue q(files("abcdefgh"), 3);  // d plays
    q.set_shuffle(true, 7);
    CHECK(q.shuffled());
    CHECK_EQ(q.index(), size_t{0});
    CHECK_EQ(q.current().name, std::string("d"));
    std::string sorted = names(q);
    std::sort(sorted.begin(), sorted.end());
    CHECK_EQ(sorted, std::string("abcdefgh"));  // every file, once
    CHECK(names(q) != std::string("dabcefgh"));
    q.step(+2);
    const std::string playing = q.current().name;
    q.set_shuffle(false, 0);
    CHECK_EQ(names(q), std::string("abcdefgh"));
    CHECK_EQ(q.current().name, playing);
}

TEST("shuffled_changes_kept") {
    PlayQueue q(files("abcdef"), 1);  // b plays
    q.set_shuffle(true, 3);
    q.insert_next(files("x")[0]);  // after b in the folder order too
    q.append(files("y")[0]);
    size_t e = 0;
    while (q.at(e).name != "e") ++e;
    CHECK(q.remove(e));
    CHECK_EQ(q.at(1).name, std::string("x"));
    q.set_shuffle(false, 0);
    CHECK_EQ(names(q), std::string("abxcdfy"));
    CHECK_EQ(q.current().name, std::string("b"));
}
