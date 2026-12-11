// SPDX-License-Identifier: GPL-3.0-or-later
#include "bounded_cache.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <tuple>
#include <utility>
#include <vector>

namespace vplayer {

namespace {

void make_dirs(const std::string &dir) {
    for (size_t p = 1; p != std::string::npos; p = dir.find('/', p + 1)) ::mkdir(dir.substr(0, p).c_str(), 0755);
    ::mkdir(dir.c_str(), 0755);
}

bool ends_with(const std::string &s, const std::string &tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool write_all(int fd, const std::string &bytes) {
    const char *p = bytes.data();
    size_t left = bytes.size();
    while (left > 0) {
        const ssize_t n = ::write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        left -= static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

bool statvfs_free_space(const std::string &dir, uint64_t *free_bytes, uint64_t *total_bytes) {
    struct statvfs st {};
    if (::statvfs(dir.c_str(), &st) != 0 || st.f_frsize == 0) return false;
    *free_bytes = static_cast<uint64_t>(st.f_bavail) * st.f_frsize;
    *total_bytes = static_cast<uint64_t>(st.f_blocks) * st.f_frsize;
    return true;
}

bool on_tmpfs(const std::string &dir) {
    struct statfs st {};
    constexpr long kTmpfsMagic = 0x01021994;
    return ::statfs(dir.c_str(), &st) == 0 && static_cast<long>(st.f_type) == kTmpfsMagic;
}

std::string cache_name(const std::string &key, const std::string &ext) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (const char c : key) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf) + "." + ext;
}

BoundedFileCache::BoundedFileCache(std::string dir, std::string ext, CacheLimits limits, FreeSpaceFn free_space)
    : dir_(std::move(dir)), ext_(std::move(ext)), limits_(limits), free_space_(std::move(free_space)) {
    if (dir_.empty()) return;
    make_dirs(dir_);
    struct stat st {};
    if (::stat(dir_.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return;
    usable_ = true;
    index_existing();
}

bool BoundedFileCache::own_name(const std::string &name) const {
    if (name.size() != 17 + ext_.size() || name[16] != '.' || name.compare(17, ext_.size(), ext_) != 0) return false;
    for (size_t i = 0; i < 16; ++i) {
        const char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

void BoundedFileCache::index_existing() {
    std::vector<std::tuple<int64_t, std::string, uint64_t>> found;  // mtime, name, counted size
    if (DIR *d = ::opendir(dir_.c_str())) {
        while (const dirent *e = ::readdir(d)) {
            const std::string name = e->d_name;
            const std::string full = dir_ + "/" + name;
            struct stat st {};
            if (::lstat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;  // links, folders: not ours
            bool leftover = false;
            for (const std::string tail : {".tmp", ".part"}) {
                if (ends_with(name, tail) && own_name(name.substr(0, name.size() - tail.size()))) {
                    ::unlink(full.c_str());  // an interrupted write
                    leftover = true;
                    break;
                }
            }
            if (!leftover && own_name(name))
                found.emplace_back(static_cast<int64_t>(st.st_mtime), name, blocks(static_cast<uint64_t>(st.st_size)));
        }
        ::closedir(d);
    }
    std::sort(found.begin(), found.end());
    std::lock_guard<std::mutex> lock(mu_);
    for (auto &[mtime, name, size] : found) {  // oldest first: the newest ends at the front
        lru_.push_front(Item{name, size, false});
        index_[lru_.front().name] = lru_.begin();
        bytes_ += size;
    }
    while (!lru_.empty() && (bytes_ > limits_.max_bytes || index_.size() > limits_.max_entries)) evict_back_locked();
}

void BoundedFileCache::evict_back_locked() {
    const Item &it = lru_.back();
    ::unlink((dir_ + "/" + it.name).c_str());
    bytes_ -= it.size;
    index_.erase(it.name);
    lru_.pop_back();
}

bool BoundedFileCache::free_space_ok_locked(uint64_t size, uint64_t *deficit) const {
    *deficit = 0;
    uint64_t free_b = 0, total_b = 0;
    if (!free_space_ || !free_space_(dir_, &free_b, &total_b)) return true;  // unknown: not checked
    const uint64_t reserve = std::max<uint64_t>(limits_.keep_free_bytes, total_b / 100 * limits_.keep_free_percent);
    if (free_b >= size + reserve) return true;
    *deficit = size + reserve - free_b;
    return false;
}

bool BoundedFileCache::make_room_locked(uint64_t size) {
    while (bytes_ + size > limits_.max_bytes || index_.size() + 1 > limits_.max_entries) {
        if (index_.size() <= limits_.protect_recent) return false;
        evict_back_locked();
    }
    uint64_t deficit = 0;
    while (!free_space_ok_locked(size, &deficit)) {
        if (index_.size() <= limits_.protect_recent) return false;
        uint64_t freed = 0;
        while (freed < deficit && index_.size() > limits_.protect_recent) {
            freed += lru_.back().size;
            evict_back_locked();
        }
    }
    return true;
}

std::string BoundedFileCache::find(const std::string &name) {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = index_.find(name);
    if (it == index_.end()) return {};
    const std::string full = dir_ + "/" + name;
    if (!it->second->touched) {
        // First use this run: the file is still there (a /tmp cleaned behind our back), and its mtime
        // keeps the order for the next start. Once per run, to spare the flash.
        struct stat st {};
        if (::lstat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
            bytes_ -= it->second->size;
            lru_.erase(it->second);
            index_.erase(it);
            return {};
        }
        ::utimensat(AT_FDCWD, full.c_str(), nullptr, AT_SYMLINK_NOFOLLOW);
        it->second->touched = true;
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    return full;
}

bool BoundedFileCache::contains(const std::string &name) const {
    std::lock_guard<std::mutex> lock(mu_);
    return index_.count(name) != 0;
}

BoundedFileCache::PutResult BoundedFileCache::put(const std::string &name, const std::string &bytes, std::string *path) {
    if (!usable_) return PutResult::Unusable;
    if (!own_name(name)) return PutResult::BadName;
    const uint64_t size = blocks(bytes.size());
    if (bytes.empty() || bytes.size() > limits_.max_file_bytes || size > limits_.max_bytes) return PutResult::TooLarge;
    std::lock_guard<std::mutex> lock(mu_);
    const std::string full = dir_ + "/" + name;
    if (auto it = index_.find(name); it != index_.end()) {  // the same name is the same content (hashed key)
        lru_.splice(lru_.begin(), lru_, it->second);
        if (path != nullptr) *path = full;
        return PutResult::Ok;
    }
    if (!make_room_locked(size)) return PutResult::NoSpace;
    const std::string tmp = full + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return PutResult::WriteFailed;
    const bool ok = write_all(fd, bytes);
    ::close(fd);
    // A cache needs atomic replacement, not durability: rename without fsync.
    if (!ok || ::rename(tmp.c_str(), full.c_str()) != 0) {
        ::unlink(tmp.c_str());
        return PutResult::WriteFailed;
    }
    lru_.push_front(Item{name, size, true});
    index_[lru_.front().name] = lru_.begin();
    bytes_ += size;
    if (path != nullptr) *path = full;
    return PutResult::Ok;
}

uint64_t BoundedFileCache::bytes() const {
    std::lock_guard<std::mutex> lock(mu_);
    return bytes_;
}

size_t BoundedFileCache::entries() const {
    std::lock_guard<std::mutex> lock(mu_);
    return index_.size();
}

const char *BoundedFileCache::result_name(PutResult r) {
    switch (r) {
        case PutResult::Ok: return "ok";
        case PutResult::TooLarge: return "too large";
        case PutResult::NoSpace: return "no space";
        case PutResult::WriteFailed: return "write failed";
        case PutResult::Unusable: return "unusable";
        case PutResult::BadName: return "bad name";
    }
    return "?";
}

}  // namespace vplayer
