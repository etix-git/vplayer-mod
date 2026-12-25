// SPDX-License-Identifier: GPL-3.0-or-later
// Network helpers and saved places (network.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "network.hpp"
#include "vlc_engine.hpp"

#include <string>

using namespace vplayer;
using K = NetEntry::Kind;

TEST("display_names") {
    CHECK_EQ(mrl_display_name("smb://nas/Films%20HD/"), std::string("Films HD"));
    CHECK_EQ(mrl_display_name("smb://nas/"), std::string("nas"));
    CHECK_EQ(mrl_display_name("smb://user@nas"), std::string("nas"));
    CHECK_EQ(mrl_display_name("https://cdn.example.com/live/stream.m3u8?token=1"), std::string("stream.m3u8"));
    CHECK_EQ(mrl_display_name("ftp://host/a/b%C3%A9.mkv"), std::string("b\xC3\xA9.mkv"));
    // TorrServer's stream URL: a percent-encoded Cyrillic name, then the query.
    CHECK_EQ(mrl_display_name("http://192.168.1.90:8090/stream/%D0%92%D0%BB%D0%B0%D1%81%D1%82%D0%B5%D0%BB%D0%B8%D0%BD"
                              "%20%D0%BA%D0%BE%D0%BB%D0%B5%D1%86.2003.mkv?link=c515b22f&index=1&play"),
             std::string("\xD0\x92\xD0\xBB\xD0\xB0\xD1\x81\xD1\x82\xD0\xB5\xD0\xBB\xD0\xB8\xD0\xBD "
                         "\xD0\xBA\xD0\xBE\xD0\xBB\xD0\xB5\xD1\x86.2003.mkv"));
}

TEST("parents") {
    CHECK_EQ(mrl_parent("smb://nas/films/a.mkv"), std::string("smb://nas/films/"));
    CHECK_EQ(mrl_parent("smb://nas/films/"), std::string("smb://nas/"));
    CHECK_EQ(mrl_parent("smb://nas/"), std::string());
    CHECK_EQ(mrl_parent("/local/path"), std::string());
}

TEST("protocols") {
    CHECK_EQ(mrl_protocol("smb://nas/"), std::string("SMB"));
    CHECK_EQ(mrl_protocol("upnp://http://192.168.1.2:8200/desc.xml"), std::string("DLNA"));
    CHECK_EQ(mrl_protocol("https://x/"), std::string("HTTPS"));
    CHECK_EQ(mrl_protocol("/usb/film.mkv"), std::string("FILE"));
}

TEST("urls") {
    CHECK(looks_like_url("https://example.com/a.m3u8"));
    CHECK(looks_like_url("rtsp://10.0.0.2:554/live"));
    CHECK(looks_like_url("smb://nas/films/"));
    CHECK(!looks_like_url("example.com/a.m3u8"));
    CHECK(!looks_like_url("://nothing"));
    CHECK(!looks_like_url("http://"));
    CHECK(!looks_like_url("http://a b"));
}

TEST("kinds") {
    CHECK(net_kind("Films", true) == K::Folder);
    CHECK(net_kind("a.MKV", false) == K::Video);
    CHECK(net_kind("song.flac", false) == K::Audio);
    CHECK(net_kind("a.srt", false) == K::Subtitle);
    CHECK(net_kind("A DLNA title", false) == K::Media);
    CHECK(net_kind("notes.txt", false) == K::Other);
    NetEntry e{"Film", "smb://nas/Film.mkv", K::Video, {}};
    CHECK(e.playable());
    const auto f = to_file_entry(e);
    CHECK_EQ(f.path, std::string("smb://nas/Film.mkv"));
}

TEST("location_names") {
    CHECK_EQ(location_name("http://10.0.0.5:8090/stream/Show.S01E02.mkv?link=abc&index=2&play"),
             std::string("Show.S01E02.mkv"));
    CHECK_EQ(location_name("/tmp/usb/sda/sda1/Film%20A.mkv"), std::string("Film%20A.mkv"));  // as it is
    CHECK_EQ(location_name("Film.mkv"), std::string("Film.mkv"));
}

TEST("launch_queue") {
    using FK = wnk::platform::FileKind;
    const std::string a = "http://10.0.0.5:8090/stream/Show.S01E01.mkv?link=abc&index=1&play";
    const std::string b = "http://10.0.0.5:8090/stream/Show.S01E02.mkv?link=abc&index=2&play";
    const std::string c = "http://10.0.0.5:8090/stream/Show.S01E03.mkv?link=abc&index=3&play";
    // Lampa's plugin: objects with titles, "index" at "play", the series' name.
    auto q = parse_launch_queue(R"({"play":")" + b + R"(","index":1,"group":"Show","queue":[{"url":")" + a +
                                R"(","title":"Pilot"},{"url":")" + b + R"(","title":"Mr. Second"},{"url":")" + c + R"("}]})");
    REQUIRE(q.queue.size() == 3);
    CHECK_EQ(q.index, size_t{1});
    CHECK_EQ(q.group, std::string("Show"));
    CHECK_EQ(q.queue[0].name, std::string("Pilot"));
    CHECK_EQ(q.queue[1].path, b);
    CHECK_EQ(q.queue[2].name, std::string("Show.S01E03.mkv"));  // no title: the file name
    CHECK(q.queue[0].kind == FK::Video);                        // by the name, not the query
    // Plain strings; no "index": found by "play".
    q = parse_launch_queue(R"({"play":")" + c + R"(","queue":[")" + a + R"(",")" + b + R"(",")" + c + R"("]})");
    REQUIRE(q.queue.size() == 3);
    CHECK_EQ(q.index, size_t{2});
    CHECK(q.group.empty());
    // A wrong "index" (another entry, out of range, negative, not a number): found by "play".
    q = parse_launch_queue(R"({"play":")" + b + R"(","index":0,"queue":[")" + a + R"(",")" + b + R"("]})");
    CHECK_EQ(q.index, size_t{1});
    q = parse_launch_queue(R"({"play":")" + b + R"(","index":7,"queue":[")" + a + R"(",")" + b + R"("]})");
    CHECK_EQ(q.index, size_t{1});
    q = parse_launch_queue(R"({"play":")" + b + R"(","index":-1,"queue":[")" + a + R"(",")" + b + R"("]})");
    CHECK_EQ(q.index, size_t{1});
    q = parse_launch_queue(R"({"play":")" + b + R"(","index":"0","queue":[")" + a + R"(",")" + b + R"("]})");
    CHECK_EQ(q.index, size_t{1});
    // Entries without a URL are left out; the index counts what is kept.
    q = parse_launch_queue(R"({"play":")" + b + R"(","queue":[{"title":"x"},5,"",")" + a + R"(",{"url":")" + b + R"("}]})");
    REQUIRE(q.queue.size() == 2);
    CHECK_EQ(q.index, size_t{1});
    // Audio by its extension.
    q = parse_launch_queue(R"({"play":"http://x/a.flac","queue":["http://x/a.flac"]})");
    REQUIRE(q.queue.size() == 1);
    CHECK(q.queue[0].kind == FK::Audio);
    // No usable list: empty, "play" plays alone.
    CHECK(parse_launch_queue(R"({"play":")" + c + R"(","queue":[")" + a + R"(",")" + b + R"("]})").queue.empty());
    CHECK(parse_launch_queue(R"({"play":")" + a + R"("})").queue.empty());
    CHECK(parse_launch_queue(R"({"play":")" + a + R"(","queue":"x"})").queue.empty());
    CHECK(parse_launch_queue(R"({"play":")" + a + R"(","queue":[]})").queue.empty());
    CHECK(parse_launch_queue(R"({"queue":[")" + a + R"("]})").queue.empty());
    CHECK(parse_launch_queue("not json").queue.empty());
    CHECK(parse_launch_queue("").queue.empty());
}

TEST("payload_launch") {
    using FK = wnk::platform::FileKind;
    // Lampa's "WebOS" player, word for word (runWebOSPlayer in src/interaction/player.js).
    const std::string url = "http://10.0.0.5:8090/stream/Show.S01E03.mkv?link=abc&index=3&play";
    auto q = parse_payload_launch(R"({"payload":[{"fullPath":")" + url + R"(","artist":"","subtitle":"",)"
                                  R"("dlnaInfo":{"flagVal":4096,"cleartextSize":"-1","contentLength":"-1","opVal":1,)"
                                  R"("protocolInfo":"http-get:*:video/x-matroska:DLNA.ORG_OP=01","duration":0},)"
                                  R"("mediaType":"VIDEO","thumbnail":"","deviceType":"DMR","album":"",)"
                                  R"("fileName":"Show.S01/Show.S01E03.mkv","lastPlayPosition":754.6}]})");
    REQUIRE(q.queue.size() == 1);
    CHECK_EQ(q.index, size_t{0});
    CHECK_EQ(q.queue[0].path, url);
    CHECK_EQ(q.queue[0].name, std::string("Show.S01E03.mkv"));  // the path's last part
    CHECK(q.queue[0].kind == FK::Video);
    CHECK_EQ(q.at_ms, int64_t{754600});  // seconds, as Lampa sends them
    CHECK(q.subtitles.empty());
    // No position (Lampa's -1); no fileName: the URL's name.
    q = parse_payload_launch(R"({"payload":[{"fullPath":")" + url + R"(","lastPlayPosition":-1}]})");
    REQUIRE(q.queue.size() == 1);
    CHECK_EQ(q.at_ms, int64_t{-1});
    CHECK_EQ(q.queue[0].name, std::string("Show.S01E03.mkv"));
    // A local file as a file:// URL.
    q = parse_payload_launch(R"({"payload":[{"fullPath":"file:///tmp/usb/sda/sda1/A%20B.mkv"}]})");
    REQUIRE(q.queue.size() == 1);
    CHECK_EQ(q.queue[0].path, std::string("/tmp/usb/sda/sda1/A B.mkv"));
    CHECK_EQ(q.queue[0].name, std::string("A B.mkv"));
    CHECK(!q.pictures);
    // A list: pictures left out (it starts with a video), "startIndex" over the payload, its position,
    // audio, a subtitle.
    q = parse_payload_launch(R"({"startIndex":2,"payload":[)"
                             R"({"fullPath":"/u/a.mkv","mediaType":"VIDEO"},)"
                             R"({"fullPath":"/u/p.jpg","mediaType":"PHOTO"},)"
                             R"({"fullPath":"/u/b.mkv","mediaType":"video","lastPlayPosition":30,"subtitle":"http://x/b.srt"},)"
                             R"({"fullPath":"/u/c.flac","mediaType":"AUDIO"},)"
                             R"({"fileName":"no path"},7]})");
    REQUIRE(q.queue.size() == 3);
    CHECK_EQ(q.index, size_t{1});  // b.mkv: third in the payload, second of what plays
    CHECK_EQ(q.at_ms, int64_t{30000});
    CHECK(q.queue[2].kind == FK::Audio);
    REQUIRE(q.subtitles.size() == 1);
    CHECK_EQ(q.subtitles[0].first, std::string("/u/b.mkv"));
    CHECK_EQ(q.subtitles[0].second, std::string("http://x/b.srt"));
    // "startIndex" at a picture: the payload's pictures, for the viewer (a picture's name without a type
    // counts, the TV's USB manager sends types); past the end: the first.
    q = parse_payload_launch(R"({"startIndex":2,"payload":[{"fullPath":"/u/a.mkv"},{"fullPath":"/u/p.jpg","mediaType":"PHOTO"},)"
                             R"({"fullPath":"/u/b.mkv"},{"fullPath":"file:///u/q%201.png","mediaType":"PHOTO"},)"
                             R"({"fullPath":"/u/r.tif"}]})");
    CHECK_EQ(q.index, size_t{1});  // startIndex 2 is b.mkv, the second video: the player, without the pictures
    CHECK(!q.pictures);
    REQUIRE(q.queue.size() == 2);
    q = parse_payload_launch(R"({"startIndex":3,"payload":[{"fullPath":"/u/a.mkv"},{"fullPath":"/u/p.jpg","mediaType":"PHOTO"},)"
                             R"({"fullPath":"/u/b.mkv"},{"fullPath":"file:///u/q%201.png","mediaType":"PHOTO"},)"
                             R"({"fullPath":"/u/r.tif","lastPlayPosition":9}]})");
    CHECK(q.pictures);
    REQUIRE(q.queue.size() == 3);  // p.jpg, q 1.png, r.tif
    CHECK_EQ(q.index, size_t{1});
    CHECK_EQ(q.queue[1].path, std::string("/u/q 1.png"));
    CHECK(q.queue[2].kind == FK::Image);
    CHECK_EQ(q.at_ms, int64_t{-1});  // no position for pictures
    q = parse_payload_launch(R"({"index":9,"payload":[{"fullPath":"/u/a.mkv","lastPlayPosition":5},{"fullPath":"/u/b.mkv"}]})");
    CHECK_EQ(q.index, size_t{0});
    CHECK_EQ(q.at_ms, int64_t{-1});
    // One picture: the viewer with it.
    q = parse_payload_launch(R"({"payload":[{"fullPath":"/u/p.jpg","mediaType":"PHOTO"}]})");
    CHECK(q.pictures);
    CHECK_EQ(q.queue.size(), size_t{1});
    // Nothing in it: empty.
    CHECK(parse_payload_launch(R"({"payload":[{"fileName":"x"}]})").queue.empty());
    CHECK(parse_payload_launch(R"({"payload":"x"})").queue.empty());
    CHECK(parse_payload_launch(R"({"play":"/u/a.mkv"})").queue.empty());
    CHECK(parse_payload_launch("not json").queue.empty());
}

TEST("saved_places") {
    SavedPlaces p;
    p.servers.push_back({"NAS", "smb://nas/films/", K::Server, {}});
    for (int i = 0; i < 12; ++i) remember_url(&p, "http://x/" + std::to_string(i));
    remember_url(&p, "http://x/5");  // moves to the front, no duplicate
    CHECK_EQ(p.urls.size(), size_t{10});
    CHECK_EQ(p.urls.front(), std::string("http://x/5"));
    const SavedPlaces back = saved_places_from_json(saved_places_json(p));
    REQUIRE(back.servers.size() == 1);
    CHECK_EQ(back.servers[0].name, std::string("NAS"));
    CHECK_EQ(back.servers[0].mrl, std::string("smb://nas/films/"));
    CHECK(back.servers[0].kind == K::Server);
    CHECK(back.urls == p.urls);
    CHECK(saved_places_from_json("not json").servers.empty());
    CHECK(saved_places_from_json("{\"servers\":[{\"name\":1}],\"urls\":[3]}").servers.empty());
}

TEST("loggable") {
    CHECK_EQ(loggable("smb://vplayer:secret@192.168.1.2/media/a.mkv"), std::string("smb://vplayer:***@192.168.1.2/media/a.mkv"));
    CHECK_EQ(loggable("smb://vplayer@nas/a.mkv"), std::string("smb://vplayer@nas/a.mkv"));
    CHECK_EQ(loggable("smb://nas/films/a@b.mkv"), std::string("smb://nas/films/a@b.mkv"));
    CHECK_EQ(loggable("/tmp/usb/a.mkv"), std::string("/tmp/usb/a.mkv"));
    CHECK_EQ(loggable("http://host:8080/live.m3u8"), std::string("http://host:8080/live.m3u8"));
    CHECK_EQ(loggable("VLC is unable to open the MRL 'smb://u:p@h/a/'. Also ftp://x:y@z/."),
             std::string("VLC is unable to open the MRL 'smb://u:***@h/a/'. Also ftp://x:***@z/."));
}

TEST("dlna_dates") {
    CHECK_EQ(parse_dlna_date("2024"), int64_t{1704067200});                       // 2024-01-01T00:00:00Z
    CHECK_EQ(parse_dlna_date("2024-03-12"), int64_t{1710201600});
    CHECK_EQ(parse_dlna_date("2024-03-12T20:15:00"), int64_t{1710274500});        // taken as UTC
    CHECK_EQ(parse_dlna_date("2024-03-12T20:15:00Z"), int64_t{1710274500});
    CHECK_EQ(parse_dlna_date("2024-03-12T22:15:00+02:00"), int64_t{1710274500});
    CHECK_EQ(parse_dlna_date("2024-03-12T18:15:00-0200"), int64_t{1710274500});
    CHECK_EQ(parse_dlna_date("2024-03-12T20:15:00.250Z"), int64_t{1710274500});
    CHECK_EQ(parse_dlna_date(" 2024-03-12 "), int64_t{1710201600});
    CHECK_EQ(parse_dlna_date(""), int64_t{0});
    CHECK_EQ(parse_dlna_date("yesterday"), int64_t{0});
    CHECK_EQ(parse_dlna_date("2024-13-01"), int64_t{0});
    CHECK_EQ(parse_dlna_date("2024-03-12Tnoon"), int64_t{0});
    CHECK_EQ(parse_dlna_date("1969-12-31"), int64_t{0});
}

TEST("sort_net_entries") {
    auto e = [](const std::string &name, K kind, int64_t date) {
        NetEntry x{name, "upnp://s/" + name, kind, {}};
        x.date_s = date;
        return x;
    };
    const std::vector<NetEntry> base = {e("b.mkv", K::Video, 200), e("Folder", K::Folder, 0), e("a.mkv", K::Video, 100),
                                        e("c.mkv", K::Media, 0), e("d.mkv", K::Video, 200)};
    auto order = [](const std::vector<NetEntry> &v) {
        std::string s;
        for (const auto &x : v) s += (s.empty() ? "" : ",") + x.name;
        return s;
    };
    auto v = base;
    sort_net_entries(&v, SortMode::Name);
    CHECK_EQ(order(v), std::string("Folder,a.mkv,b.mkv,c.mkv,d.mkv"));
    v = base;
    sort_net_entries(&v, SortMode::Newest);
    CHECK_EQ(order(v), std::string("Folder,b.mkv,d.mkv,a.mkv,c.mkv"));
    v = base;
    sort_net_entries(&v, SortMode::Oldest);
    CHECK_EQ(order(v), std::string("Folder,a.mkv,b.mkv,d.mkv,c.mkv"));
    CHECK(net_has_dates(base));
    CHECK(net_has_dates({e("Folder", K::Folder, 5), e("x.mkv", K::Video, 0)}));  // folders count
    CHECK(!net_has_dates({e("Folder", K::Folder, 0), e("x.mkv", K::Video, 0)}));
    CHECK(!net_has_dates({e("NAS", K::Server, 5)}));  // servers never sort by date
    // A folder of folders (seasons, one folder per film): by date among themselves.
    std::vector<NetEntry> dirs = {e("Season 1", K::Folder, 100), e("Season 2", K::Folder, 300), e("Extras", K::Folder, 0)};
    sort_net_entries(&dirs, SortMode::Newest);
    CHECK_EQ(order(dirs), std::string("Season 2,Season 1,Extras"));
}

TEST("list deadline: the viewer's time at a sign-in is not the server's") {
    ListDeadline d(100);
    CHECK(!d.passed(60, false));
    CHECK(!d.passed(500, true));   // typing
    CHECK(!d.passed(60, false));   // the limit starts again after the answer
    CHECK(d.passed(40, false));
}
