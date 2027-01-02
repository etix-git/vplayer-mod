// SPDX-License-Identifier: GPL-3.0-or-later
// Picture in picture: the launch parameters and the box (pip.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "pip.hpp"

#include <string>

using vplayer::pip::window_type;

TEST("pip: the window type") {
    const auto type = [](const char *params) { return window_type(params).value_or("(none)"); };
    CHECK_EQ(type(R"({"play": "/tmp/usb/sda/sda1/a.mkv", "pip": true})"), std::string("_WEBOS_WINDOW_TYPE_FLOATING"));
    CHECK_EQ(type(R"({"pip": true, "windowType": "overlay"})"), std::string("_WEBOS_WINDOW_TYPE_OVERLAY"));
    CHECK_EQ(type(R"({"pip": true, "windowType": "_WEBOS_WINDOW_TYPE_POPUP"})"), std::string("_WEBOS_WINDOW_TYPE_POPUP"));
    CHECK_EQ(type(R"({"pip": true, "windowType": ""})"), std::string("_WEBOS_WINDOW_TYPE_FLOATING"));
}

TEST("pip: not asked") {
    CHECK(!window_type(""));
    CHECK(!window_type("not json"));
    CHECK(!window_type(R"({"play": "/a.mkv"})"));
    CHECK(!window_type(R"({"pip": false})"));
    CHECK(!window_type(R"({"pip": "1232,672,640,360"})"));
    CHECK(!window_type(R"({"pip": 1})"));
}

TEST("pip: the box") {
    using vplayer::pip::box;
    const auto same = [](wnk::Rect a, wnk::Rect b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; };
    CHECK(same(box(3, 2), {1232, 672, 640, 360}));  // bottom right, M
    CHECK(same(box(0, 2), {48, 48, 640, 360}));     // top left
    CHECK(same(box(1, 0), {1488, 48, 384, 216}));   // top right, XS
    CHECK(same(box(2, 4), {48, 492, 960, 540}));    // bottom left, XL
    CHECK(same(box(3, 1), {1360, 744, 512, 288}));  // S
    CHECK(same(box(3, 3), {1104, 600, 768, 432}));  // L
    CHECK(same(box(9, -1), box(3, 0)));             // clamped
}

TEST("pip: region") {
    CHECK_EQ(vplayer::pip::region({1232, 672, 640, 360}), std::string("1232,672,640,360"));
}

TEST("pip: resource taken") {
    using vplayer::pip::resource_taken;
    // The kit's Starfish lines as the Hub's events.log has them (starfish_backend.cpp: "event type=%d num=%lld %s").
    CHECK_EQ(resource_taken("starfish", R"(event type=10002 num=0 {"serviceType":"audio","videoSinkType":"unknown","audioSinkType":"main_sound","code":16})"),
             std::string("audio"));
    CHECK_EQ(resource_taken("starfish", R"(event type=10002 num=0 {"serviceType":"all","videoSinkType":"main_video","audioSinkType":"main_sound","code":16})"),
             std::string("all"));
    CHECK(resource_taken("starfish", R"(event type=10002 num=0 {"serviceType":"all","videoSinkType":"main_video","audioSinkType":"main_sound","code":8})").empty());
    CHECK(resource_taken("vplayer", R"(event type=10002 num=0 {"serviceType":"audio","code":16})").empty());
    CHECK(resource_taken("starfish", R"(event type=100020 num=0 {"serviceType":"audio","code":16})").empty());
    CHECK(resource_taken("starfish", "event type=10002 num=0 {broken").empty());
    CHECK(resource_taken("starfish", "first frame presented (pts 392000000 ns)").empty());
}

TEST("pip: survival mode") {
    using vplayer::pip::survival_command;
    CHECK_EQ(survival_command("/media/developer/apps/usr/palm/applications/com.sostk.vplayer", {"com.sostk.vplayer"}),
             std::string("/bin/sh '/media/developer/apps/usr/palm/applications/com.sostk.vplayer/scripts/survival-mode.sh' "
                         "on com.sostk.vplayer"));
    CHECK_EQ(survival_command("/usr/palm/applications/com.webos.app.mediadiscovery",
                              {"com.sostk.vplayer", "com.webos.app.mediadiscovery"}),
             std::string("/bin/sh '/usr/palm/applications/com.webos.app.mediadiscovery/scripts/survival-mode.sh' "
                         "on com.sostk.vplayer com.webos.app.mediadiscovery"));
    CHECK_EQ(survival_command("/usr/palm/applications/com.webos.app.mediadiscovery", {}),
             std::string("/bin/sh '/usr/palm/applications/com.webos.app.mediadiscovery/scripts/survival-mode.sh' off"));
    CHECK(survival_command("", {"com.sostk.vplayer"}).empty());
    CHECK(survival_command("/tmp/it's", {"com.sostk.vplayer"}).empty());
}
