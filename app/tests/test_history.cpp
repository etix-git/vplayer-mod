// SPDX-License-Identifier: GPL-3.0-or-later
// Resume points and "Continue watching" (history.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "history.hpp"

#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace vplayer;

namespace {
HistoryEntry entry(const std::string &path, int64_t pos, int64_t len) {
    HistoryEntry e;
    e.path = path;
    e.name = path.substr(path.rfind('/') + 1);
    e.position_ms = pos;
    e.length_ms = len;
    return e;
}
}  // namespace

TEST("watched") {
    CHECK(!is_watched(10'000, 0));
    CHECK(!is_watched(60'000, 600'000));
    CHECK(is_watched(571'000, 600'000));      // last 5 % of 10 min = 30 s
    CHECK(!is_watched(569'000, 600'000));
    CHECK(is_watched(7'080'001, 7'200'000));  // 2 h: last 2 min
    CHECK(!is_watched(6'800'000, 7'200'000));
}

TEST("record_and_resume") {
    std::vector<HistoryEntry> h;
    history_record(&h, entry("/usb/a.mkv", 600'000, 7'200'000));
    history_record(&h, entry("/usb/b.mkv", 20'000, 7'200'000));  // too early to resume
    history_record(&h, entry("smb://nas/c.mkv", 3'000'000, 7'200'000));
    CHECK_EQ(history_resume_ms(h, "/usb/a.mkv"), int64_t{600'000});
    CHECK_EQ(history_resume_ms(h, "/usb/b.mkv"), int64_t{0});
    CHECK_EQ(history_resume_ms(h, "/usb/none.mkv"), int64_t{0});
    CHECK_EQ(h.front().path, std::string("smb://nas/c.mkv"));  // newest first
    history_record(&h, entry("/usb/a.mkv", 900'000, 7'200'000));  // the same file again: moves up
    CHECK_EQ(h.size(), size_t{3});
    CHECK_EQ(h.front().path, std::string("/usb/a.mkv"));
    CHECK_EQ(history_resume_ms(h, "/usb/a.mkv"), int64_t{900'000});
    history_record(&h, entry("/usb/a.mkv", 7'190'000, 7'200'000));  // to the end: watched
    CHECK(h.front().watched);
    CHECK_EQ(history_resume_ms(h, "/usb/a.mkv"), int64_t{0});
}

TEST("continue_list") {
    std::vector<HistoryEntry> h;
    history_record(&h, entry("/a", 600'000, 7'200'000));
    history_record(&h, entry("/b", 7'190'000, 7'200'000));  // watched
    history_record(&h, entry("/c", 5'000, 7'200'000));      // barely started
    history_record(&h, entry("/d", 100'000, 7'200'000));
    const auto c = history_continue(h, 10);
    REQUIRE(c.size() == 2);
    CHECK_EQ(c[0].path, std::string("/d"));
    CHECK_EQ(c[1].path, std::string("/a"));
    CHECK_EQ(history_continue(h, 1).size(), size_t{1});
}

TEST("bookmarks") {
    std::vector<HistoryEntry> h;
    CHECK(history_add_bookmark(&h, "/a.mkv", "a.mkv", 90'000));    // creates the entry
    CHECK(history_add_bookmark(&h, "/a.mkv", "a.mkv", 30'000));
    CHECK(!history_add_bookmark(&h, "/a.mkv", "a.mkv", 31'000));   // within 2 s of one
    REQUIRE(h.size() == 1);
    CHECK(h[0].bookmarks_ms == (std::vector<int64_t>{30'000, 90'000}));  // in order
    history_record(&h, entry("/a.mkv", 600'000, 7'200'000));        // playing again keeps them
    CHECK_EQ(h[0].bookmarks_ms.size(), size_t{2});
    const auto back = history_from_json(history_json(h));
    REQUIRE(back.size() == 1);
    CHECK(back[0].bookmarks_ms == h[0].bookmarks_ms);
}

TEST("set_watched") {
    std::vector<HistoryEntry> h;
    history_record(&h, entry("/a", 90'000, 600'000));
    history_record(&h, entry("/b", 60'000, 600'000));
    history_add_bookmark(&h, "/a", "a", 5'000);
    history_set_watched(&h, "/a", "a", true, 100);
    REQUIRE(h.size() == 2);
    CHECK_EQ(h[0].path, std::string("/a"));
    CHECK(h[0].watched);
    CHECK_EQ(h[0].position_ms, int64_t{0});
    CHECK_EQ(h[0].bookmarks_ms.size(), size_t{1});
    CHECK_EQ(history_resume_ms(h, "/a"), int64_t{0});
    history_set_watched(&h, "/new", "new", true, 100);  // never played
    CHECK(h[0].watched);
    CHECK_EQ(h[0].name, std::string("new"));
    history_set_watched(&h, "/a", "a", false, 200);
    CHECK_EQ(h[1].path, std::string("/a"));  // in its place
    CHECK(!h[1].watched);
    history_set_watched(&h, "/none", "none", false, 200);  // nothing to unmark
    CHECK_EQ(h.size(), size_t{3});
}

TEST("cap_and_json") {
    std::vector<HistoryEntry> h;
    for (int i = 0; i < 1050; ++i) history_record(&h, entry("/f" + std::to_string(i), 60'000, 600'000));
    CHECK_EQ(h.size(), kHistoryMax);
    CHECK_EQ(h.front().path, std::string("/f1049"));
    const auto back = history_from_json(history_json(h));
    REQUIRE(back.size() == h.size());
    CHECK_EQ(back[3].path, h[3].path);
    CHECK_EQ(back[3].position_ms, h[3].position_ms);
    CHECK_EQ(back[3].length_ms, h[3].length_ms);
    CHECK(history_from_json("[{\"x\":1}, 5, {\"p\":\"/ok\"}]").size() == 1);
    CHECK(history_from_json("nope").empty());
}

namespace {
// A store in memory, counting writes.
class MemStore : public wnk::storage::KeyValueStore {
 public:
    MemStore() : KeyValueStore(wnk::storage::kDefaultMaxValueBytes) {}
    std::map<std::string, std::string> data;
    std::atomic<int> puts{0};
    wnk::storage::Status get(std::string_view key, wnk::storage::Entry *out) override {
        const auto it = data.find(std::string(key));
        if (it == data.end()) return wnk::storage::Status::NotFound;
        out->value = it->second;
        out->revision = 1;
        return wnk::storage::Status::Ok;
    }
    wnk::storage::PutResult put(std::string_view key, std::string_view value, uint64_t) override {
        data[std::string(key)] = std::string(value);
        ++puts;
        return {wnk::storage::Status::Ok, 1};
    }
    wnk::storage::Status remove(std::string_view key, uint64_t) override {
        data.erase(std::string(key));
        return wnk::storage::Status::Ok;
    }
    const char *backend_name() const override { return "memory"; }
};
}  // namespace

TEST("save_job") {
    MemStore store;
    PlayHistory h;
    CHECK(!h.save_job());  // no store yet
    h.adopt(&store, {entry("/usb/a.mkv", 600'000, 7'200'000)});  // adopting does not store

    // A job stores the list as it was when taken.
    auto first = h.save_job();
    CHECK(static_cast<bool>(first));
    first();
    CHECK_EQ(store.puts.load(), 1);
    CHECK_EQ(read_history(&store).size(), size_t{1});

    // A newer change stores (on the pool); the older job run after it writes nothing.
    wnk::async::WorkerPool pool(1);
    h.record(entry("/usb/b.mkv", 900'000, 7'200'000), pool);
    // (shutdown would drop it if still queued: what save_job is for) Wait for the save instead.
    for (int i = 0; i < 400 && store.puts.load() < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    pool.shutdown(std::chrono::milliseconds(2000));
    CHECK_EQ(store.puts.load(), 2);
    first();
    CHECK_EQ(store.puts.load(), 2);
    CHECK_EQ(read_history(&store).size(), size_t{2});

    // A job of the same generation as the last save has nothing to add.
    h.save_job()();
    CHECK_EQ(store.puts.load(), 2);
}

// Settings → Reset all settings: the list goes at once, its stored copy when the job runs, and a save
// taken before it does not bring it back.
TEST("clear_job") {
    MemStore store;
    PlayHistory h;
    CHECK(!h.clear_job());  // no store
    h.adopt(&store, {entry("/usb/a.mkv", 600'000, 7'200'000)});
    auto before = h.save_job();
    const uint64_t gen = h.generation();
    auto clear = h.clear_job();
    CHECK(static_cast<bool>(clear));
    CHECK(h.entries().empty());
    CHECK(h.generation() > gen);
    store.put("play.history", "[]", 0);  // something stored
    clear();
    CHECK(store.data.find("play.history") == store.data.end());
    before();  // older than the clear: writes nothing
    CHECK(store.data.find("play.history") == store.data.end());
}
