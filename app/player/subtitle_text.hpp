// SPDX-License-Identifier: GPL-3.0-or-later
//
// Text subtitles as libVLC's demuxers hand them out (through the wnk_bridge stream output), turned
// into webos-native-app-kit cues for the hardware path, where VLC does not decode or draw them.
//
//   'subt'  SubRip and plain text (Matroska S_TEXT/UTF8, subtitle files, MP4 'text'): HTML-like
//           tags (<i>, <font ...>) and ASS override blocks ({\an8}) are removed
//   'ssa '  ASS/SSA events "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text" (the
//           Matroska form; VLC's subtitle file reader produces the same); the stream's setup data is
//           the script header, for styled rendering with libass
//   'tx3g'  3GPP timed text (MP4): a 16-bit length, the text, then style boxes (ignored)
//   'wvtt'  WebVTT as ISO boxes (MP4, and Matroska/WebM, which VLC repacks): vttc → payl; vtte is
//           an empty cue
//
// Text that is valid UTF-8 is read as UTF-8; other text in its declared encoding, else the viewer's
// (subtitle_encoding.hpp, passed as `fallback`), else Windows-1252, as VLC's own subtitle decoder does.
// Everything here is pure: no libVLC, testable on the host.
#pragma once

#include "clock_look.hpp"
#include "subtitle_look.hpp"

#include "wnk/media/media.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace vplayer {

// Whether the hardware path can show a subtitle codec (a VLC fourcc), and how (Bitmap: see
// subtitle_bitmap.hpp).
wnk::media::SubtitleKind subtitle_kind(uint32_t vlc_fourcc);

// One packet → a cue of `track` from `start_us`, lasting `length_us` (0: until the next cue).
// nullptr if the codec is not a text one this file handles or the packet is malformed. An empty
// payload gives an empty cue, which clears the track. Every line also comes as an ASS event, drawn
// by libass with subtitle_ass_header() (the viewer's look); the plain text is the fallback.
std::shared_ptr<const wnk::media::SubtitleCue> text_subtitle_cue(uint32_t vlc_fourcc, const uint8_t *data, size_t size,
                                                                 const char *encoding, int track, int64_t start_us,
                                                                 int64_t length_us, const std::string &fallback = {});

// The script header text subtitles without one of their own are drawn with (all but styled ASS):
// one "Default" style from the viewer's look. `room`: what the player's controls take at that edge
// while they show, a fraction of the height (the bar under Bottom, the title line over Top); the
// distance from the edge is at least that. `font`: the style's font, a face attached to the track by its
// full name (Settings → Subtitle font), drawn as it is; empty: Inter, bold (Pylon Default, which
// libass finds as the bundled Fallback-Latin, Inter SemiBold).
std::string subtitle_ass_header(const SubtitleLook &look = {}, float room = 0, const std::string &font = {});
// The script the player's clock is drawn with: one "Default" style from its look, `font_px` high on
// a 1920x1080 script, top-left aligned 100 pixels in (the caller places the drawn text; the margin
// keeps the outline from being cut). No box.
std::string clock_ass_header(const ClockLook &look, int font_px);
// A SubRip line as an ASS event: its tags (<i>, <font color>) as overrides, its own {\an8}... kept.
// `always`: also lines without tags (empty otherwise). `read_order`: unique per event of a track
// (libass drops a packet whose ReadOrder it has seen).
std::string subrip_ass_event(const std::string &utf8_text, bool always = false, int read_order = 0);
// A line of plain text (teletext, captions, MP4 text, WebVTT) as an ASS event: braces escaped, line
// breaks as \N.
std::string plain_ass_event(const std::string &utf8_text, int read_order);
// `cue` with an ASS event made from its plain text when it has text and no event (teletext and
// captions come as plain text); anything else as it is.
std::shared_ptr<const wnk::media::SubtitleCue> with_ass_event(std::shared_ptr<const wnk::media::SubtitleCue> cue);

// Helpers, exposed for tests.
// Valid UTF-8 out; `fallback`: the encoding for text that is not UTF-8 and declares none.
std::string subtitle_utf8(const std::string &text, const char *encoding, const std::string &fallback = {});
std::string subrip_plain_text(const std::string &text);                    // tags and {\...} removed

}  // namespace vplayer
