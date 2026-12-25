// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's queue: the files it plays in turn (a folder's, a playlist's, an album's), the one
// playing, and the viewer's changes to it: play a file next, move one up or down, take one out, and
// shuffle. Shuffle puts the playing file first and the rest in a random order after it; turning it off
// puts every file back in the order it had (with the files taken out gone, and those added since in
// their place), and playback goes on from the same file. Pure: testable on the host.
#pragma once

#include "wnk/platform/files.hpp"

#include <cstdint>
#include <vector>

namespace vplayer {

class PlayQueue {
 public:
    PlayQueue() = default;
    // `index` is clamped to the last file.
    PlayQueue(std::vector<wnk::platform::FileEntry> files, size_t index);

    bool empty() const { return files_.empty(); }
    size_t size() const { return files_.size(); }
    size_t index() const { return index_; }
    const wnk::platform::FileEntry &current() const { return files_[index_]; }
    const wnk::platform::FileEntry &at(size_t i) const { return files_[i]; }
    bool has_next() const { return index_ + 1 < files_.size(); }
    bool has_previous() const { return index_ > 0; }

    // The file at `i` becomes the playing one. False when there is none there.
    bool go_to(size_t i);
    // The next (+1) or previous (-1) file; false past either end.
    bool step(int delta);

    // The file at `i` moves to just after the playing one. False for the playing file itself.
    bool play_next(size_t i);
    // A file from elsewhere: just after the playing one, or at the end.
    void insert_next(wnk::platform::FileEntry file);
    void append(wnk::platform::FileEntry file);
    // The file at `i` swaps with its neighbour (-1 up, +1 down); the playing file's place follows.
    bool move(size_t i, int delta);
    // Takes the file at `i` out. False for the playing file (it is still on screen).
    bool remove(size_t i);

    bool shuffled() const { return shuffled_; }
    // `seed` picks the random order (tests give a fixed one).
    void set_shuffle(bool on, uint32_t seed);

 private:
    std::vector<wnk::platform::FileEntry> files_;
    std::vector<uint64_t> ids_;    // files_[i]'s id: the same file wherever it moves
    std::vector<uint64_t> order_;  // the ids in their order before shuffle (kept while shuffled)
    size_t index_ = 0;
    bool shuffled_ = false;
    uint64_t next_id_ = 0;

    void sync_order();  // not shuffled: the order before shuffle is the order now
    void insert_at(size_t at, wnk::platform::FileEntry file, bool next);
};

}  // namespace vplayer
