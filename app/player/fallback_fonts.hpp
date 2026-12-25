// SPDX-License-Identifier: GPL-3.0-or-later
//
// The letters Inter lacks (Arabic, the Indian scripts, Chinese, Japanese, Korean and more), for libass: assets/fonts/Fallback-*.ttf,
// made by tools/make-fallback-fonts.py. libass finds them by their family, "sans-serif", once they
// are added to a track as fonts a video carries are.
#pragma once

#include "wnk/media/media.hpp"

#include <string>
#include <vector>

namespace vplayer {

// The fallback fonts in `font_dir`; one that cannot be read is left out. Read once, then shared.
// Main thread.
std::vector<wnk::media::FontAttachment> fallback_fonts(const std::string &font_dir);

}  // namespace vplayer
