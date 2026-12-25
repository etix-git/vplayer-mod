// SPDX-License-Identifier: GPL-3.0-or-later
// The second subtitle's files (player/text_subtitles.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/text_subtitles.hpp"

#include <string>

using namespace vplayer;

TEST("subrip") {
    const std::string srt =
        "\xEF\xBB\xBF" "1\r\n00:00:01,500 --> 00:00:03,000\r\n<i>Hello</i> &amp; welcome\r\n{\\an8}there\r\n\r\n"
        "2\n00:01:00,000 --> 00:01:02,250\nSecond\n\n"
        "3\n00:00:00,500 --> 00:00:01,000\n\n\n"  // no text: dropped
        "4\nbroken --> line\nNope\n";
    const auto cues = parse_text_subtitles("film.srt", srt);
    REQUIRE(cues.size() == 2);
    CHECK_EQ(cues[0].start_ms, int64_t{1500});
    CHECK_EQ(cues[0].end_ms, int64_t{3000});
    CHECK_EQ(cues[0].text, std::string("Hello & welcome\nthere"));
    CHECK_EQ(cues[1].start_ms, int64_t{60000});
    CHECK_EQ(cues[1].end_ms, int64_t{62250});
}

TEST("webvtt") {
    const std::string vtt =
        "WEBVTT\n\nNOTE a comment\n\n00:02.000 --> 00:04.000 align:start line:0\n<v Ann>Hi <c.yellow>you</c>\n\n"
        "intro\n01:00:00.000 --> 01:00:01.000\nLate\n";
    const auto cues = parse_text_subtitles("a.vtt", vtt);
    REQUIRE(cues.size() == 2);
    CHECK_EQ(cues[0].start_ms, int64_t{2000});
    CHECK_EQ(cues[0].text, std::string("Hi you"));
    CHECK_EQ(cues[1].start_ms, int64_t{3600000});
}

TEST("ass") {
    const std::string ass =
        "[Script Info]\nTitle: x\n\n[V4+ Styles]\nFormat: Name, Fontname\n\n[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:05.10,0:00:07.00,Default,,0,0,0,,{\\i1}One, two{\\i0}\\Nthree\\hfour\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,{\\p1}m 0 0 l 10 10{\\p0}\n"
        "Comment: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,not shown\n";
    const auto cues = parse_text_subtitles("a.ass", ass);
    REQUIRE(cues.size() == 1);
    CHECK_EQ(cues[0].start_ms, int64_t{5100});
    CHECK_EQ(cues[0].end_ms, int64_t{7000});
    CHECK_EQ(cues[0].text, std::string("One, two\nthree four"));
}

TEST("cues_at") {
    const std::vector<TextCue> cues = {{0, 1000, "a"}, {500, 3000, "b"}, {2000, 2500, "c"}, {4000, 5000, "d"}};
    CHECK(cues_at(cues, 700) == (std::vector<size_t>{0, 1}));
    CHECK(cues_at(cues, 2200) == (std::vector<size_t>{1, 2}));
    CHECK(cues_at(cues, 3500).empty());
    CHECK(cues_at(cues, 5000).empty());
    CHECK(cues_at(cues, -1).empty());
}

TEST("is_utf8") {
    CHECK(is_utf8("plain"));
    CHECK(is_utf8("Привет"));
    CHECK(!is_utf8("\xCF\xF0\xE8"));  // Windows-1251
    CHECK(!is_utf8("\xC3"));          // cut short
}
