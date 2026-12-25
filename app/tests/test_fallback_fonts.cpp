// SPDX-License-Identifier: GPL-3.0-or-later
// The fallback subtitle fonts (player/fallback_fonts.hpp).
#define WNK_TEST_MAIN
#include "wnk_test.hpp"

#include "player/fallback_fonts.hpp"

#include <string>

using namespace vplayer;

TEST("fallback fonts: every script is read from the font folder") {
    const auto fonts = fallback_fonts(VPLAYER_TEST_FONT_DIR);
    CHECK_EQ(fonts.size(), size_t{24});
    for (const auto &f : fonts) CHECK(f.data && f.data->size() > 10000);
}

TEST("fallback fonts: a folder without them gives none") {
    CHECK(fallback_fonts("/nonexistent").empty());
}
