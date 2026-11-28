// SPDX-License-Identifier: GPL-3.0-or-later
// The player's clock: the time as shown, its sizes and its distances from the edge (clock_look.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "clock_look.hpp"

#include <string>

using namespace vplayer;

// 24-hour, with and without the leading zero.
TEST("format_clock_24") {
    CHECK_EQ(format_clock(0, 5, true, false), std::string("00:05"));
    CHECK_EQ(format_clock(0, 5, false, false), std::string("0:05"));
    CHECK_EQ(format_clock(9, 7, true, false), std::string("09:07"));
    CHECK_EQ(format_clock(9, 7, false, false), std::string("9:07"));
    CHECK_EQ(format_clock(13, 0, false, false), std::string("13:00"));
    CHECK_EQ(format_clock(23, 59, true, false), std::string("23:59"));
}

// 12-hour: midnight and noon are 12, the afternoon counts from 1.
TEST("format_clock_ampm") {
    CHECK_EQ(format_clock(0, 5, false, true), std::string("12:05 AM"));
    CHECK_EQ(format_clock(0, 5, true, true), std::string("12:05 AM"));
    CHECK_EQ(format_clock(9, 7, true, true), std::string("09:07 AM"));
    CHECK_EQ(format_clock(9, 7, false, true), std::string("9:07 AM"));
    CHECK_EQ(format_clock(11, 59, false, true), std::string("11:59 AM"));
    CHECK_EQ(format_clock(12, 0, true, true), std::string("12:00 PM"));
    CHECK_EQ(format_clock(13, 7, true, true), std::string("01:07 PM"));
    CHECK_EQ(format_clock(13, 7, false, true), std::string("1:07 PM"));
    CHECK_EQ(format_clock(23, 59, false, true), std::string("11:59 PM"));
}

// Out-of-range input wraps instead of printing nonsense.
TEST("format_clock_wraps") {
    CHECK_EQ(format_clock(24, 0, true, false), std::string("00:00"));
    CHECK_EQ(format_clock(-1, 60, true, false), std::string("23:00"));
}

// Five sizes, each larger than the one before; out of range clamps.
TEST("clock_scale") {
    for (int i = 1; i <= 4; ++i) CHECK(clock_scale(i) > clock_scale(i - 1));
    CHECK_EQ(clock_scale(-3), clock_scale(0));
    CHECK_EQ(clock_scale(9), clock_scale(4));
}

// 0, 5, then 10 to 100 by 10; a stored value picks the nearest.
TEST("clock_margins") {
    const auto &m = clock_margins();
    REQUIRE(m.size() == size_t{12});
    CHECK_EQ(m[0], 0);
    CHECK_EQ(m[1], 5);
    CHECK_EQ(m[2], 10);
    CHECK_EQ(m.back(), 100);
    for (size_t i = 3; i < m.size(); ++i) CHECK_EQ(m[i] - m[i - 1], 10);
    CHECK_EQ(clock_margin_index(5), 1);
    CHECK_EQ(clock_margin_index(40), 5);
    CHECK_EQ(clock_margin_index(7), 1);    // nearer 5 than 10
    CHECK_EQ(clock_margin_index(-20), 0);
    CHECK_EQ(clock_margin_index(500), 11);
}
