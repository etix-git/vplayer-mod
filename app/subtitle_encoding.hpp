// SPDX-License-Identifier: GPL-3.0-or-later
//
// The character encoding of text subtitles that do not say theirs (SubRip and other subtitle files
// without a byte order mark, Matroska S_TEXT/ASCII), as VLC's "subsdec-encoding" option names it.
// Text that is valid UTF-8 is read as UTF-8 whatever is chosen (VLC's subsdec does the same with
// subsdec-autodetect-utf8, its default), so a choice only changes the files that need it.
//
// Both decoding paths use it: the software path through libVLC's subsdec (":subsdec-encoding=", which
// converts with the TV's iconv), the TV decoder path through to_utf8() here (built-in tables for the
// single-byte code pages; iconv for Chinese, Japanese and Korean). Pure: testable on the host.
#pragma once

#include <string>
#include <vector>

namespace vplayer {

struct SubtitleEncoding {
    const char *label;  // English, N_() marked: shown as tr(label)
    const char *name;   // the iconv name, as subsdec-encoding takes it; "" for Automatic
};

// The choices in Settings and the player's panel, in the order shown; the first is Automatic.
const std::vector<SubtitleEncoding> &subtitle_encodings();
// Index of `name` in subtitle_encodings() (case-insensitive); 0 (Automatic) when it is not one.
int subtitle_encoding_index(const std::string &name);

// The code page subtitles in a language (ISO 639-1) most often come in when they are not UTF-8: the
// one VLC's translations give ("GetACP"). Windows-1252 for languages without their own.
const char *language_encoding(const std::string &language);
// The encoding to read subtitles with: `setting` when it names one, else (Automatic) the code page of
// `subtitle_language` (Settings, ISO 639-1; "any" and "" are no language), else of `ui_language`.
std::string resolve_subtitle_encoding(const std::string &setting, const std::string &subtitle_language,
                                      const std::string &ui_language);

// `bytes` in `encoding` → UTF-8. Code pages without a character for a byte give U+FFFD. Windows-1252
// when `encoding` is unknown or iconv cannot convert from it.
std::string to_utf8(const std::string &bytes, const std::string &encoding);

}  // namespace vplayer
