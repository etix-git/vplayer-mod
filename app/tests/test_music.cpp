// SPDX-License-Identifier: GPL-3.0-or-later
// Albums from folders (music.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "music.hpp"

using namespace vplayer;
using wnk::platform::FileEntry;
using wnk::platform::FileKind;

namespace {
FileEntry f(const std::string &path, FileKind k) {
    FileEntry e;
    e.path = path;
    e.name = path.substr(path.rfind('/') + 1);
    e.kind = k;
    return e;
}
}  // namespace

TEST("albums") {
    const std::vector<FileEntry> files = {
        f("/usb/Music/Zeta/Best/10 Ten.mp3", FileKind::Audio), f("/usb/Music/Zeta/Best/2 Two.mp3", FileKind::Audio),
        f("/usb/Music/Zeta/Best/Folder.JPG", FileKind::Image), f("/usb/Music/Zeta/Best/back.jpg", FileKind::Image),
        f("/usb/Music/Alpha/Live/a.flac", FileKind::Audio), f("/usb/Music/Alpha/Live/only.png", FileKind::Image),
        f("/usb/loose.ogg", FileKind::Audio)};
    const auto albums = build_albums(files);
    REQUIRE(albums.size() == 3);
    // Artist order: "" (the drive's parent "usb"... ) then Alpha then Zeta.
    const Album *best = nullptr, *live = nullptr;
    for (const auto &a : albums) {
        if (a.title == "Best") best = &a;
        if (a.title == "Live") live = &a;
    }
    REQUIRE(best != nullptr && live != nullptr);
    CHECK_EQ(best->artist, std::string("Zeta"));
    CHECK_EQ(best->cover, std::string("/usb/Music/Zeta/Best/Folder.JPG"));
    REQUIRE(best->tracks.size() == 2);
    CHECK_EQ(best->tracks[0].name, std::string("2 Two.mp3"));  // natural order
    CHECK_EQ(live->cover, std::string("/usb/Music/Alpha/Live/only.png"));  // the only image
}

TEST("covers") {
    CHECK_EQ(pick_cover({"/a/x.jpg", "/a/y.jpg"}), std::string());
    CHECK_EQ(pick_cover({"/a/x.jpg", "/a/AlbumArtSmall.jpg"}), std::string("/a/AlbumArtSmall.jpg"));
    CHECK_EQ(pick_cover({"/a/front.png", "/a/cover.jpg"}), std::string("/a/cover.jpg"));
}

TEST("tag_order") {
    std::vector<TrackTags> t(3);
    t[0].number = 3;
    t[1].number = 1;
    t[2].number = 2;
    CHECK(tag_order(t) == (std::vector<size_t>{1, 2, 0}));
    t[2].number = 0;  // one untagged: the folder's order stays
    CHECK(tag_order(t) == (std::vector<size_t>{0, 1, 2}));
    CHECK(tag_order({}).empty());
    CHECK(read_tags(nullptr, {"/a.mp3"}).size() == 1);
}

TEST("group_artists") {
    std::vector<Album> a(4);
    a[0].artist = "Zed";
    a[1].artist = "artist 10";
    a[2].artist = "";  // a drive's root
    a[3].artist = "artist 2";
    std::vector<Album> b = a;
    b.push_back(a[0]);
    const auto g = group_artists(b);
    REQUIRE(g.size() == 3);
    CHECK_EQ(g[0].name, std::string("artist 2"));
    CHECK_EQ(g[1].name, std::string("artist 10"));
    CHECK_EQ(g[2].name, std::string("Zed"));
    CHECK(g[2].albums == (std::vector<size_t>{0, 4}));
}

TEST("split_genres") {
    CHECK(split_genres("") == std::vector<std::string>{});
    CHECK(split_genres(" Rock ") == std::vector<std::string>{"Rock"});
    CHECK(split_genres("Rock; Pop;;") == (std::vector<std::string>{"Rock", "Pop"}));
    CHECK(split_genres("R&B/Soul") == std::vector<std::string>{"R&B/Soul"});
}

TEST("tag cache") {
    FileEntry a = f("/usb/A/1.mp3", FileKind::Audio);
    a.size = 100;
    a.modified_s = 5;
    TagCache cache;
    TrackTags t;
    t.title = "Één";
    t.genre = "Jazz";
    t.number = 3;
    t.duration_ms = 61000;
    cache_tags(&cache, a, t);
    const TagCache back = tag_cache_from_json(tag_cache_json(cache));
    const TrackTags *got = cached_tags(back, a);
    REQUIRE(got != nullptr);
    CHECK_EQ(got->title, std::string("Één"));
    CHECK_EQ(got->genre, std::string("Jazz"));
    CHECK_EQ(got->number, 3);
    CHECK_EQ(got->duration_ms, int64_t{61000});
    FileEntry changed = a;
    changed.size = 101;  // the file changed: read again
    CHECK(cached_tags(back, changed) == nullptr);
    CHECK(tag_cache_from_json("not json").empty());
    CHECK(tag_cache_from_json(R"({"v":1,"t":{"/x":[1,2,"a"]}})").empty());
}

TEST("group_genres") {
    std::vector<FileEntry> files = {f("/u/Ar/One/1.mp3", FileKind::Audio), f("/u/Ar/One/2.mp3", FileKind::Audio),
                                    f("/u/Ar/Two/a.mp3", FileKind::Audio), f("/u/Ar/Two/b.mp3", FileKind::Audio)};
    const auto albums = build_albums(files);
    REQUIRE(albums.size() == 2);
    TagCache cache;
    auto put = [&](size_t album, size_t track, const char *genre, int number) {
        TrackTags t;
        t.genre = genre;
        t.number = number;
        cache_tags(&cache, albums[album].tracks[track], t);
    };
    put(0, 0, "rock", 2);
    put(0, 1, "Rock; Pop", 1);  // tag order: 2.mp3 before 1.mp3
    put(1, 0, "Jazz", 0);
    // b.mp3 never read: in no genre
    const auto genres = group_genres(albums, cache);
    REQUIRE(genres.size() == 3);
    CHECK_EQ(genres[0].name, std::string("Jazz"));
    CHECK_EQ(genres[1].name, std::string("Pop"));
    CHECK_EQ(genres[2].name, std::string("Rock"));  // spelt as first found (in tag order)
    REQUIRE(genres[2].tracks.size() == 2);
    CHECK(genres[2].tracks[0] == std::make_pair(size_t{0}, size_t{1}));
    CHECK(genres[2].tracks[1] == std::make_pair(size_t{0}, size_t{0}));
    CHECK(genres[0].tracks.size() == 1);
}
