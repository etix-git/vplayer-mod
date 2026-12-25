// SPDX-License-Identifier: GPL-3.0-or-later
//
// Subtitle files the app reads itself, for the second subtitle (the player draws it, on either path,
// while VLC shows the first): SubRip (.srt), WebVTT (.vtt) and ASS/SSA (.ass, .ssa) as plain text.
// Styling, positions and drawings are dropped; italics and colours too. Pure, tested on the host.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vplayer {

struct TextCue {
    int64_t start_ms = 0, end_ms = 0;
    std::string text;  // lines joined by '\n'
};

// Whether `s` is UTF-8 (a BOM allowed); the caller converts it from the subtitle encoding otherwise.
bool is_utf8(const std::string &s);

// `text` (UTF-8) as cues sorted by start; `name` (the file's) says which format, else the text does.
// Empty when none could be read.
std::vector<TextCue> parse_text_subtitles(const std::string &name, const std::string &text);

// The cues of `cues` (sorted by start) showing at `ms`, in start order (indexes).
std::vector<size_t> cues_at(const std::vector<TextCue> &cues, int64_t ms);

}  // namespace vplayer
