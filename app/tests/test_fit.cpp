// SPDX-License-Identifier: GPL-3.0-or-later
// Fitting text and buttons to their room (ui/fit.hpp): the Info tab's middle ellipsis and a dialog's
// button rows.
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "ui/fit.hpp"

#include <string>
#include <vector>

using namespace vplayer::ui;

namespace {
// 10 px a character (UTF-8 aware), as a font with one advance would measure.
float chars10(std::string_view s) {
    float n = 0;
    for (const unsigned char c : s) n += (c & 0xC0) != 0x80 ? 10.0f : 0.0f;
    return n;
}
}  // namespace

TEST("fit_middle_keeps_what_fits") {
    CHECK_EQ(fit_middle("Movie.mkv", 90, chars10), std::string("Movie.mkv"));
    CHECK_EQ(fit_middle("", 0, chars10), std::string());
}

TEST("fit_middle_keeps_both_ends") {
    // 25 characters into 11: 10 kept around the ellipsis, the start the bigger half.
    const std::string name = "The.Long.Release.Name.mkv";
    const std::string fit = fit_middle(name, 110, chars10);
    CHECK_EQ(fit, std::string("The.L\xE2\x80\xA6" "e.mkv"));
    CHECK(chars10(fit) <= 110);
    CHECK_EQ(fit_middle(name, 10, chars10), std::string("\xE2\x80\xA6"));  // only the ellipsis fits
}

TEST("fit_middle_cuts_between_characters") {
    const std::string name = "\xD0\x9A\xD0\xB8\xD0\xBD\xD0\xBE.\xD0\xA4\xD0\xB8\xD0\xBB\xD1\x8C\xD0\xBC.mkv";  // Кино.Фильм.mkv
    const std::string fit = fit_middle(name, 70, chars10);
    CHECK(chars10(fit) <= 70);
    CHECK_EQ(fit, std::string("\xD0\x9A\xD0\xB8\xD0\xBD\xE2\x80\xA6" "mkv"));  // Кин…mkv
}

TEST("button_rows_one_row_when_they_fit") {
    CHECK(button_rows({100, 100, 100}, 24, 400) == std::vector<size_t>{3});
    CHECK(button_rows({}, 24, 400) == std::vector<size_t>{0});
}

TEST("button_rows_two_rows_balanced") {
    // Five buttons, 1501 wide in one row, into 1128: the narrowest widest row.
    const std::vector<float> ru = {359, 465, 255, 194, 180};
    const auto rows = button_rows(ru, 24, 1128);
    CHECK(rows == (std::vector<size_t>{2, 3}));
    // Three rows when two do not do.
    CHECK(button_rows({300, 300, 300, 300, 300}, 24, 650) == (std::vector<size_t>{2, 2, 1}));
}

TEST("button_rows_a_list_when_many_or_wide") {
    CHECK(button_rows(std::vector<float>(8, 200), 24, 1128).empty());  // eight buttons: one under another
    CHECK(button_rows({900, 900, 900, 900}, 24, 800).empty());        // each wider than the room
}
