// SPDX-License-Identifier: GPL-3.0-or-later
//
// Making text and buttons fit their room, apart from drawing (so they can be tested): a value
// shortened in its middle (the Info tab's file name keeps its extension), and buttons broken into
// rows (a dialog's, which the kit puts in one row whatever its width).
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace vplayer::ui {

// `text` as it is when measure(text) <= width; else its start, "…" and its end, as much of both as
// fits (the end gets the smaller half), cut between UTF-8 characters. Just "…" when nothing more fits.
std::string fit_middle(const std::string &text, float width, const std::function<float(std::string_view)> &measure);

// How buttons this wide go into rows `room` wide, `gap` apart: the number in each row, top to bottom,
// in their order. One row when they fit; else two or three (up to six buttons, the widest row as
// narrow as can be); empty: one under another (more buttons, or too wide even so).
std::vector<size_t> button_rows(const std::vector<float> &widths, float gap, float room);

}  // namespace vplayer::ui
