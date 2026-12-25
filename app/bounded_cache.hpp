// SPDX-License-Identifier: GPL-3.0-or-later
//
// A folder of cache files that never grows past its limits: thumbnails and prepared pictures.
//
// Each file is named "<16 hex digits>.<ext>" (cache_name) and is a plain file that the kit's image
// loader opens as file://. Before anything is written, the least recently used files are deleted until
// the new one fits within `max_bytes` and `max_entries`. The new file is written as "<name>.tmp" and
// then renamed, and the .tmp counts towards the limit, so the folder stays within the limits at every
// moment. A file also has to leave enough free space on its partition: at least `keep_free_bytes` and
// `keep_free_percent` of the partition. If it would not, more old files go, and if that still does not
// help, nothing is written. On the TV the fallback folder is /tmp, which is RAM.
//
// When the cache is created it indexes only its own files (regular files named as above, by mtime),
// deletes its own leftover "<name>.tmp" and "<name>.part" files, and trims the rest to the limits.
// Other files, folders and links are never touched. Sizes are counted in whole 4 KiB blocks, as the
// partition spends them.
//
// Thread-safe. File I/O runs under the lock: one writer thread per cache is the expected use.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <mutex>
#include <string>

namespace vplayer {

struct CacheLimits {
    uint64_t max_bytes = 32u << 20;
    size_t max_entries = 64;
    uint64_t max_file_bytes = 3u << 20;      // a bigger file is refused (TooLarge)
    uint64_t keep_free_bytes = 64u << 20;    // left free on the partition after a write
    unsigned keep_free_percent = 10;         // ...and at least this share of the partition
    size_t protect_recent = 3;               // the most recently used files are never evicted for a put
};

// Free and total bytes of the partition holding `dir`; false when unknown (then the check is skipped).
using FreeSpaceFn = std::function<bool(const std::string &dir, uint64_t *free_bytes, uint64_t *total_bytes)>;
bool statvfs_free_space(const std::string &dir, uint64_t *free_bytes, uint64_t *total_bytes);
// Whether `dir` is on a tmpfs (RAM): on the TV, the /tmp fallback of app_dir_for.
bool on_tmpfs(const std::string &dir);

// "<16 hex digits>.<ext>" from a 64-bit FNV-1a hash of `key`.
std::string cache_name(const std::string &key, const std::string &ext);

class BoundedFileCache {
 public:
    enum class PutResult { Ok, TooLarge, NoSpace, WriteFailed, Unusable, BadName };

    // `dir` is created if missing. `ext` without the dot ("jpg", "bmp").
    BoundedFileCache(std::string dir, std::string ext, CacheLimits limits, FreeSpaceFn free_space = statvfs_free_space);
    BoundedFileCache(const BoundedFileCache &) = delete;
    BoundedFileCache &operator=(const BoundedFileCache &) = delete;

    bool usable() const { return usable_; }
    const std::string &dir() const { return dir_; }
    const CacheLimits &limits() const { return limits_; }

    // The full path of `name` if it is cached (it becomes the most recent), else "".
    std::string find(const std::string &name);
    // Whether `name` is cached, without changing the order.
    bool contains(const std::string &name) const;
    // Stores `bytes` as `name`, making room first. On Ok, *path (if given) is the file's full path.
    PutResult put(const std::string &name, const std::string &bytes, std::string *path = nullptr);

    uint64_t bytes() const;    // counted in 4 KiB blocks
    size_t entries() const;
    static const char *result_name(PutResult r);
    static uint64_t blocks(uint64_t size) { return (size + 4095) / 4096 * 4096; }

 private:
    struct Item {
        std::string name;
        uint64_t size = 0;      // counted size (blocks)
        bool touched = false;   // mtime refreshed this run (at most once: flash wear)
    };
    using Lru = std::list<Item>;  // front: most recent

    bool own_name(const std::string &name) const;
    void index_existing();
    void evict_back_locked();
    bool make_room_locked(uint64_t size);
    bool free_space_ok_locked(uint64_t size, uint64_t *deficit) const;

    std::string dir_;
    std::string ext_;
    CacheLimits limits_;
    FreeSpaceFn free_space_;
    bool usable_ = false;
    mutable std::mutex mu_;
    Lru lru_;
    std::map<std::string, Lru::iterator> index_;
    uint64_t bytes_ = 0;
};

}  // namespace vplayer
