// SPDX-License-Identifier: GPL-3.0-or-later
#include "play_queue.hpp"

#include <algorithm>
#include <random>
#include <utility>

namespace vplayer {

PlayQueue::PlayQueue(std::vector<wnk::platform::FileEntry> files, size_t index) : files_(std::move(files)) {
    index_ = files_.empty() ? 0 : std::min(index, files_.size() - 1);
    for (size_t i = 0; i < files_.size(); ++i) ids_.push_back(next_id_++);
    order_ = ids_;
}

void PlayQueue::sync_order() {
    if (!shuffled_) order_ = ids_;
}

bool PlayQueue::go_to(size_t i) {
    if (i >= files_.size()) return false;
    index_ = i;
    return true;
}

bool PlayQueue::step(int delta) {
    const long target = static_cast<long>(index_) + delta;
    if (target < 0 || target >= static_cast<long>(files_.size())) return false;
    index_ = static_cast<size_t>(target);
    return true;
}

bool PlayQueue::play_next(size_t i) {
    if (i >= files_.size() || i == index_) return false;
    auto file = std::move(files_[i]);
    const uint64_t id = ids_[i];
    files_.erase(files_.begin() + static_cast<long>(i));
    ids_.erase(ids_.begin() + static_cast<long>(i));
    if (i < index_) --index_;
    files_.insert(files_.begin() + static_cast<long>(index_ + 1), std::move(file));
    ids_.insert(ids_.begin() + static_cast<long>(index_ + 1), id);
    sync_order();
    return true;
}

void PlayQueue::insert_at(size_t at, wnk::platform::FileEntry file, bool next) {
    const uint64_t id = next_id_++;
    if (shuffled_) {
        // In the order before shuffle: after the playing file too (or at the end).
        auto it = order_.end();
        if (next && !ids_.empty()) {
            it = std::find(order_.begin(), order_.end(), ids_[index_]);
            if (it != order_.end()) ++it;
        }
        order_.insert(it, id);
    }
    files_.insert(files_.begin() + static_cast<long>(at), std::move(file));
    ids_.insert(ids_.begin() + static_cast<long>(at), id);
    sync_order();
}

void PlayQueue::insert_next(wnk::platform::FileEntry file) {
    insert_at(files_.empty() ? 0 : index_ + 1, std::move(file), true);
}

void PlayQueue::append(wnk::platform::FileEntry file) { insert_at(files_.size(), std::move(file), false); }

bool PlayQueue::move(size_t i, int delta) {
    const long j = static_cast<long>(i) + delta;
    if (i >= files_.size() || j < 0 || j >= static_cast<long>(files_.size()) || delta == 0) return false;
    const auto k = static_cast<size_t>(j);
    std::swap(files_[i], files_[k]);
    std::swap(ids_[i], ids_[k]);
    if (index_ == i) {
        index_ = k;
    } else if (index_ == k) {
        index_ = i;
    }
    sync_order();
    return true;
}

bool PlayQueue::remove(size_t i) {
    if (i >= files_.size() || i == index_) return false;
    order_.erase(std::remove(order_.begin(), order_.end(), ids_[i]), order_.end());
    files_.erase(files_.begin() + static_cast<long>(i));
    ids_.erase(ids_.begin() + static_cast<long>(i));
    if (i < index_) --index_;
    return true;
}

void PlayQueue::set_shuffle(bool on, uint32_t seed) {
    if (on == shuffled_) return;
    if (files_.empty()) {
        shuffled_ = on;
        return;
    }
    const uint64_t playing = ids_[index_];
    std::vector<size_t> at(files_.size());  // the new order, as positions in files_ now
    if (on) {
        order_ = ids_;
        std::vector<size_t> rest;
        for (size_t i = 0; i < files_.size(); ++i)
            if (i != index_) rest.push_back(i);
        std::mt19937 rng(seed);
        std::shuffle(rest.begin(), rest.end(), rng);
        at[0] = index_;
        std::copy(rest.begin(), rest.end(), at.begin() + 1);
    } else {
        for (size_t k = 0; k < order_.size(); ++k)
            at[k] = static_cast<size_t>(std::find(ids_.begin(), ids_.end(), order_[k]) - ids_.begin());
    }
    std::vector<wnk::platform::FileEntry> files;
    std::vector<uint64_t> ids;
    for (const size_t i : at) {
        files.push_back(std::move(files_[i]));
        ids.push_back(ids_[i]);
    }
    files_ = std::move(files);
    ids_ = std::move(ids);
    index_ = static_cast<size_t>(std::find(ids_.begin(), ids_.end(), playing) - ids_.begin());
    shuffled_ = on;
}

}  // namespace vplayer
