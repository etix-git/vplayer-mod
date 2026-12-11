// SPDX-License-Identifier: GPL-3.0-or-later
// The bounded cache folder (bounded_cache.hpp): its limits hold after every write, at start-up too, and
// it touches nothing but its own files.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "bounded_cache.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using namespace vplayer;

namespace {

std::string temp_dir() {
    char tmpl[] = "/tmp/vplayer-cache-XXXXXX";
    const char *d = mkdtemp(tmpl);
    return d != nullptr ? std::string(d) : std::string();
}

void remove_tree(const std::string &dir) {
    if (dir.rfind("/tmp/vplayer-cache-", 0) == 0) (void)std::system(("rm -rf '" + dir + "'").c_str());
}

void write_file(const std::string &path, size_t size) {
    std::ofstream f(path, std::ios::binary);
    f << std::string(size, 'x');
}

bool exists(const std::string &path) {
    struct stat st {};
    return ::lstat(path.c_str(), &st) == 0;
}

void set_mtime(const std::string &path, long seconds) {
    timeval tv[2] = {{seconds, 0}, {seconds, 0}};
    ::utimes(path.c_str(), tv);
}

struct Usage {
    uint64_t bytes = 0;
    size_t files = 0, tmp = 0;
};

// What is on the disk: the cache's own files (in 4 KiB blocks, as the cache counts) and leftovers.
Usage usage(const std::string &dir, const std::string &ext) {
    Usage u;
    if (DIR *d = ::opendir(dir.c_str())) {
        while (const dirent *e = ::readdir(d)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            struct stat st {};
            if (::lstat((dir + "/" + name).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
                ++u.tmp;
            } else if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
                ++u.files;
                u.bytes += BoundedFileCache::blocks(static_cast<uint64_t>(st.st_size));
            }
        }
        ::closedir(d);
    }
    return u;
}

CacheLimits small_limits() {
    CacheLimits l;
    l.max_bytes = 256u << 10;
    l.max_entries = 10;
    l.max_file_bytes = 40u << 10;
    l.keep_free_bytes = 0;
    l.keep_free_percent = 0;
    l.protect_recent = 3;
    return l;
}

FreeSpaceFn unknown_space() {
    return [](const std::string &, uint64_t *, uint64_t *) { return false; };
}

}  // namespace

TEST("names") {
    const std::string a = cache_name("/usb/a.jpg|100|5", "jpg");
    CHECK_EQ(a.size(), size_t{20});
    CHECK(a.compare(16, 4, ".jpg") == 0);
    CHECK_EQ(a, cache_name("/usb/a.jpg|100|5", "jpg"));
    CHECK(a != cache_name("/usb/a.jpg|101|5", "jpg"));
}

TEST("the limits hold after every write") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    const CacheLimits limits = small_limits();
    BoundedFileCache cache(dir, "jpg", limits, unknown_space());
    REQUIRE(cache.usable());
    uint32_t seed = 12345;
    auto next = [&seed] {
        seed = seed * 1103515245u + 12345u;
        return seed >> 8;
    };
    for (int i = 0; i < 1000; ++i) {
        const size_t size = 1 + next() % limits.max_file_bytes;
        const auto r = cache.put(cache_name("file " + std::to_string(i), "jpg"), std::string(size, 'p'));
        REQUIRE(r == BoundedFileCache::PutResult::Ok);
        if (next() % 3 == 0) (void)cache.find(cache_name("file " + std::to_string(i / 2), "jpg"));  // reads reorder
        const Usage u = usage(dir, ".jpg");
        REQUIRE(u.bytes <= limits.max_bytes);
        REQUIRE(u.files <= limits.max_entries);
        REQUIRE(u.tmp == 0);
        REQUIRE(u.bytes == cache.bytes());
        REQUIRE(u.files == cache.entries());
    }
    remove_tree(dir);
}

TEST("start-up: leftovers go, the rest is trimmed, other files stay") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    std::vector<std::string> own;
    for (int i = 0; i < 5; ++i) {
        own.push_back(cache_name("old " + std::to_string(i), "jpg"));
        write_file(dir + "/" + own.back(), 100u << 10);  // 25 blocks each
        set_mtime(dir + "/" + own.back(), 1000000 + i);  // own[4] is the newest
    }
    const std::string tmp = dir + "/" + cache_name("cut", "jpg") + ".tmp";
    const std::string part = dir + "/" + cache_name("cut2", "jpg") + ".part";
    write_file(tmp, 10);
    write_file(part, 10);
    write_file(dir + "/notes.txt", 10);                 // not ours
    write_file(dir + "/readme.tmp", 10);                // a .tmp, but not named as ours
    const std::string outside = dir + "-target";
    write_file(outside, 10);
    const std::string link = dir + "/" + cache_name("link", "jpg");
    REQUIRE(::symlink(outside.c_str(), link.c_str()) == 0);  // named as ours, but a link
    const std::string sub = dir + "/" + cache_name("sub", "jpg");
    REQUIRE(::mkdir(sub.c_str(), 0755) == 0);           // named as ours, but a folder

    CacheLimits limits = small_limits();
    limits.max_bytes = 250u << 10;  // room for two of the five
    BoundedFileCache cache(dir, "jpg", limits, unknown_space());
    CHECK(!exists(tmp));
    CHECK(!exists(part));
    CHECK(exists(dir + "/notes.txt"));
    CHECK(exists(dir + "/readme.tmp"));
    CHECK(exists(link));
    CHECK(exists(outside));
    CHECK(exists(sub));
    CHECK_EQ(cache.entries(), size_t{2});
    CHECK(cache.contains(own[4]) && cache.contains(own[3]));  // the newest two
    for (int i = 0; i < 3; ++i) CHECK(!exists(dir + "/" + own[static_cast<size_t>(i)]));
    CHECK(cache.bytes() <= limits.max_bytes);
    ::unlink(outside.c_str());
    remove_tree(dir);
}

TEST("the most recent files survive a write") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    CacheLimits limits = small_limits();
    limits.max_entries = 4;
    BoundedFileCache cache(dir, "jpg", limits, unknown_space());
    const std::string a = cache_name("a", "jpg"), b = cache_name("b", "jpg"), c = cache_name("c", "jpg"),
                      d = cache_name("d", "jpg"), e = cache_name("e", "jpg");
    for (const auto &n : {a, b, c, d}) REQUIRE(cache.put(n, "data") == BoundedFileCache::PutResult::Ok);
    CHECK(!cache.find(a).empty());  // a is the most recent now; b the oldest
    REQUIRE(cache.put(e, "data") == BoundedFileCache::PutResult::Ok);
    CHECK(cache.contains(a));
    CHECK(!cache.contains(b));
    CHECK(!exists(dir + "/" + b));
    remove_tree(dir);
}

TEST("no free space: old files go, then nothing is written") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    uint64_t free_bytes = 1ull << 30;
    CacheLimits limits = small_limits();
    limits.keep_free_bytes = 64u << 20;
    limits.keep_free_percent = 10;
    BoundedFileCache cache(dir, "jpg", limits, [&free_bytes](const std::string &, uint64_t *f, uint64_t *t) {
        *f = free_bytes;
        *t = 4ull << 30;
        return true;
    });
    std::vector<std::string> names;
    for (int i = 0; i < 6; ++i) {
        names.push_back(cache_name("n" + std::to_string(i), "jpg"));
        REQUIRE(cache.put(names.back(), "data") == BoundedFileCache::PutResult::Ok);
    }
    // 4 GiB partition: 10 % = 410 MiB must stay free. 1 GiB free: fine. 100 MiB free: not.
    free_bytes = 100u << 20;
    const std::string late = cache_name("late", "jpg");
    CHECK(cache.put(late, "data") == BoundedFileCache::PutResult::NoSpace);
    CHECK(!cache.contains(late));
    CHECK(!exists(dir + "/" + late));
    CHECK(usage(dir, ".jpg").tmp == 0);
    CHECK_EQ(cache.entries(), size_t{3});  // evicted down to the protected three, the newest
    CHECK(cache.contains(names[5]) && cache.contains(names[4]) && cache.contains(names[3]));
    remove_tree(dir);
}

TEST("refused: too large, bad names") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    const CacheLimits limits = small_limits();
    BoundedFileCache cache(dir, "jpg", limits, unknown_space());
    CHECK(cache.put(cache_name("big", "jpg"), std::string(limits.max_file_bytes + 1, 'x')) ==
          BoundedFileCache::PutResult::TooLarge);
    CHECK(cache.put(cache_name("empty", "jpg"), "") == BoundedFileCache::PutResult::TooLarge);
    CHECK(cache.put("../escape.jpg", "x") == BoundedFileCache::PutResult::BadName);
    CHECK(cache.put(cache_name("x", "bmp"), "x") == BoundedFileCache::PutResult::BadName);
    CHECK(cache.put("0123456789ABCDEF.jpg", "x") == BoundedFileCache::PutResult::BadName);  // upper case
    CHECK_EQ(cache.entries(), size_t{0});
    CHECK_EQ(usage(dir, ".jpg").files, size_t{0});
    remove_tree(dir);
}

TEST("the same name is stored once; a vanished file is dropped") {
    const std::string dir = temp_dir();
    REQUIRE(!dir.empty());
    BoundedFileCache cache(dir, "jpg", small_limits(), unknown_space());
    const std::string n = cache_name("same", "jpg");
    std::string path;
    REQUIRE(cache.put(n, "one", &path) == BoundedFileCache::PutResult::Ok);
    CHECK_EQ(path, dir + "/" + n);
    REQUIRE(cache.put(n, "one") == BoundedFileCache::PutResult::Ok);
    CHECK_EQ(cache.entries(), size_t{1});
    // Found once (so the next find trusts the index), then removed behind the cache's back.
    BoundedFileCache again(dir, "jpg", small_limits(), unknown_space());  // a new run: not yet touched
    ::unlink((dir + "/" + n).c_str());
    CHECK(again.find(n).empty());
    CHECK_EQ(again.entries(), size_t{0});
    CHECK_EQ(again.bytes(), uint64_t{0});
    remove_tree(dir);
}
