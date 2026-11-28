// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/subtitle_text.hpp"

#include "wnk/media/subtitles.hpp"
#include "wnk/media/webvtt.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace vplayer {

namespace media = wnk::media;

namespace {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) | static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8 |
           static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16 | static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24;
}
constexpr uint32_t kSubt = fourcc('s', 'u', 'b', 't');
constexpr uint32_t kSsa = fourcc('s', 's', 'a', ' ');
constexpr uint32_t kTx3g = fourcc('t', 'x', '3', 'g');
constexpr uint32_t kWebVtt = fourcc('w', 'v', 't', 't');

bool valid_utf8(const std::string &s) {
    size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<uint8_t>(s[i]);
        size_t more;  // continuation bytes
        if (c < 0x80) {
            more = 0;
        } else if (c >= 0xC2 && c < 0xE0) {
            more = 1;
        } else if (c >= 0xE0 && c < 0xF0) {
            more = 2;
        } else if (c >= 0xF0 && c < 0xF5) {
            more = 3;
        } else {
            return false;
        }
        if (i + more >= s.size()) return false;  // truncated sequence
        for (size_t k = 1; k <= more; ++k)
            if ((static_cast<uint8_t>(s[i + k]) & 0xC0) != 0x80) return false;
        i += more + 1;
    }
    return true;
}

void put_utf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | cp >> 6);
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | cp >> 12);
        out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | cp >> 18);
        out += static_cast<char>(0x80 | (cp >> 12 & 0x3F));
        out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Windows-1252 (a superset of ISO-8859-1 for printable text) → UTF-8.
std::string cp1252_to_utf8(const std::string &s) {
    static const uint16_t high[32] = {0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                                      0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
                                      0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                      0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178};
    std::string out;
    out.reserve(s.size() + s.size() / 4);
    for (const char ch : s) {
        const auto c = static_cast<uint8_t>(ch);
        put_utf8(out, c >= 0x80 && c < 0xA0 ? high[c - 0x80] : c);
    }
    return out;
}

std::string utf16_to_utf8(const uint8_t *p, size_t n, bool big_endian) {
    std::string out;
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t u = big_endian ? (p[i] << 8 | p[i + 1]) : (p[i + 1] << 8 | p[i]);
        if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {
            const uint32_t lo = big_endian ? (p[i + 2] << 8 | p[i + 3]) : (p[i + 3] << 8 | p[i + 2]);
            if (lo >= 0xDC00 && lo < 0xE000) {
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        put_utf8(out, u);
    }
    return out;
}

// CRLF → LF, literal \N and \n (ASS line breaks that leak into SubRip) → LF, each line trimmed,
// blank lines dropped.
std::string tidy_lines(const std::string &s) {
    std::string flat;
    flat.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') continue;
        if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == 'N' || s[i + 1] == 'n')) {
            flat += '\n';
            ++i;
            continue;
        }
        flat += s[i];
    }
    std::string out;
    size_t start = 0;
    while (start <= flat.size()) {
        size_t end = flat.find('\n', start);
        if (end == std::string::npos) end = flat.size();
        size_t a = start, b = end;
        while (a < b && std::isspace(static_cast<unsigned char>(flat[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(flat[b - 1]))) --b;
        if (b > a) {
            if (!out.empty()) out += '\n';
            out.append(flat, a, b - a);
        }
        start = end + 1;
    }
    return out;
}

uint32_t be32(const uint8_t *p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

// WebVTT sample (ISO/IEC 14496-30): the cue payloads of every vttc box, one per line group.
bool wvtt_text(const uint8_t *d, size_t n, std::string *out) {
    out->clear();
    size_t i = 0;
    while (i + 8 <= n) {
        const uint32_t size = be32(d + i);
        if (size < 8 || i + size > n) return false;
        if (std::memcmp(d + i + 4, "vttc", 4) == 0) {
            size_t j = i + 8;
            while (j + 8 <= i + size) {
                const uint32_t cs = be32(d + j);
                if (cs < 8 || j + cs > i + size) return false;
                if (std::memcmp(d + j + 4, "payl", 4) == 0) {
                    if (!out->empty()) *out += '\n';
                    out->append(reinterpret_cast<const char *>(d + j + 8), cs - 8);
                }
                j += cs;
            }
        }
        i += size;  // vtte (an empty cue) and anything else: nothing to show
    }
    return true;
}

}  // namespace

media::SubtitleKind subtitle_kind(uint32_t f) {
    switch (f) {
        case kSubt:
        case kSsa:
        case kTx3g:
        case kWebVtt:
        case fourcc('t', 'e', 'l', 'x'):  // teletext (teletext.hpp)
            return media::SubtitleKind::Text;
        case fourcc('b', 'd', 'p', 'g'):  // Blu-ray PGS
        case fourcc('s', 'p', 'u', ' '):  // DVD
        case fourcc('d', 'v', 'b', 's'):  // DVB
            return media::SubtitleKind::Bitmap;  // subtitle_bitmap.hpp
        default: return media::SubtitleKind::None;
    }
}

std::string subtitle_utf8(const std::string &text, const char *encoding) {
    if (encoding != nullptr && (strcasecmp(encoding, "UTF-16") == 0 || strcasecmp(encoding, "UTF-16BE") == 0 ||
                                strcasecmp(encoding, "UTF-16LE") == 0)) {
        const auto *p = reinterpret_cast<const uint8_t *>(text.data());
        return utf16_to_utf8(p, text.size(), strcasecmp(encoding, "UTF-16LE") != 0);
    }
    if (valid_utf8(text)) return text;
    return cp1252_to_utf8(text);
}

std::string subrip_plain_text(const std::string &text) {
    std::string no_overrides;
    no_overrides.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '{' && i + 1 < text.size() && text[i + 1] == '\\') {
            const size_t close = text.find('}', i);
            if (close != std::string::npos) {
                i = close;
                continue;
            }
        }
        no_overrides += text[i];
    }
    return tidy_lines(media::webvtt_plain_text(tidy_lines(no_overrides)));
}

namespace {
// An ASS colour, "&HAABBGGRR": `rgb` 0xRRGGBB at `opacity` 0..1 (ASS's alpha counts transparency).
std::string ass_colour(uint32_t rgb, float opacity) {
    const long a = std::lround((1 - std::clamp(opacity, 0.0f, 1.0f)) * 255);
    char buf[16];
    std::snprintf(buf, sizeof buf, "&H%02lX%02X%02X%02X", a, static_cast<unsigned>(rgb & 0xFF),
                  static_cast<unsigned>((rgb >> 8) & 0xFF), static_cast<unsigned>((rgb >> 16) & 0xFF));
    return buf;
}
}  // namespace

std::string subtitle_ass_header(const SubtitleLook &look, float room) {
    const int size = static_cast<int>(1080 * subtitle_scale(look.size) + 0.5f);
    // The outline's width in script pixels (one decimal); none when it would not show.
    const float outline = look.outline_opacity() > 0 ? std::round(size * outline_fraction(look.outline) * 10) / 10 : 0;
    char outline_text[16];
    std::snprintf(outline_text, sizeof outline_text, "%g", outline);
    // A box: BorderStyle 4, one box per event in BackColour, padded by Shadow, with the glyphs'
    // outline still drawn (libass 0.17); none: BorderStyle 1, outline only.
    const bool box = look.box();
    const int pad = box ? static_cast<int>(size * 0.25f + 0.5f) : 0;
    // Where: bottom or top centre, or the middle of the left or right side, `margin` from that edge.
    // At the sides the lines wrap in that half (the other margin keeps 55 % of the width clear).
    const int margin = std::clamp(look.margin, 0, 300);
    const int clear = std::max(margin, static_cast<int>(1080 * room + 0.5f));
    int align = 2, ml = 96, mr = 96, mv = 0;
    switch (look.position) {
        case SubtitleLook::Top: align = 8, mv = clear; break;
        case SubtitleLook::Left: align = 4, ml = margin, mr = 1056; break;
        case SubtitleLook::Right: align = 6, ml = 1056, mr = margin; break;
        default: align = 2, mv = clear; break;
    }
    return "[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\nScaledBorderAndShadow: yes\n\n"
           "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
           "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
           "MarginL, MarginR, MarginV, Encoding\n"
           "Style: Default,Inter," + std::to_string(size) + "," + ass_colour(look.colour, look.text_opacity()) +
           ",&H000000FF," + ass_colour(look.outline_colour, look.outline_opacity()) + "," +
           ass_colour(look.box_colour, box ? look.box_opacity() : 0) + ",-1,0,0,0,100,100,0,0," + (box ? "4," : "1,") +
           outline_text + "," + std::to_string(pad) + "," + std::to_string(align) + "," + std::to_string(ml) + "," +
           std::to_string(mr) + "," + std::to_string(mv) + ",1\n\n"
           // The standard event format: libass maps Matroska-style packets ("ReadOrder, Layer, Style,
           // ...") onto it, skipping its first three names (Layer, Start, End).
           "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
}

std::string clock_ass_header(const ClockLook &look, int font_px) {
    const int size = std::max(1, font_px);
    // The outline as the subtitles have it: a fraction of the text size, none when it would not show.
    const float outline = look.outline_opacity() > 0 ? std::round(size * outline_fraction(look.outline) * 10) / 10 : 0;
    char outline_text[16];
    std::snprintf(outline_text, sizeof outline_text, "%g", outline);
    return "[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\nScaledBorderAndShadow: yes\n\n"
           "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
           "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
           "MarginL, MarginR, MarginV, Encoding\n"
           "Style: Default,Inter," + std::to_string(size) + "," + ass_colour(look.colour, look.text_opacity()) +
           ",&H000000FF," + ass_colour(look.outline_colour, look.outline_opacity()) + ",&HFF000000,-1,0,0,0,100,100,0,0,1," +
           outline_text + ",0,7,100,100,100,1\n\n"
           "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
}

std::string plain_ass_event(const std::string &text, int read_order) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') continue;
        if (c == '\n') {
            out += "\\N";
        } else if (c == '{' || c == '}') {
            out += '\\';
            out += c;
        } else if (c == '\\') {
            out += c;
            // A backslash before N, n, h or a brace would be an escape: a word joiner keeps it text.
            const char next = i + 1 < text.size() ? text[i + 1] : 0;
            if (next == 'N' || next == 'n' || next == 'h' || next == '{' || next == '}') out += "⁠";
        } else {
            out += c;
        }
    }
    return std::to_string(read_order) + ",0,Default,,0,0,0,," + out;
}

std::shared_ptr<const media::SubtitleCue> with_ass_event(std::shared_ptr<const media::SubtitleCue> cue) {
    if (!cue || !cue->ass_events.empty() || cue->text.empty() || !cue->bitmaps.empty()) return cue;
    auto styled = std::make_shared<media::SubtitleCue>(*cue);
    styled->ass_events.push_back(plain_ass_event(cue->text, static_cast<int>(cue->start_us / 1000)));
    return styled;
}

namespace {
// SubRip's HTML-style tags that libass draws (italic, bold, underline, strike-through, colour).
bool has_style_tags(const std::string &text) {
    std::string low = text;
    for (auto &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (const char *t : {"<i>", "<b>", "<u>", "<s>", "<font"})
        if (low.find(t) != std::string::npos) return true;
    return false;
}
}  // namespace

std::string subrip_ass_event(const std::string &text, bool always, int read_order) {
    // Plain lines stay plain text; placed ({\an8}) or styled (<i>, <font color>) ones go to libass.
    if (!always && text.find("{\\") == std::string::npos && !has_style_tags(text)) return {};
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') continue;
        if (c == '\n') {
            out += "\\N";
            continue;
        }
        if (c == '<') {
            const size_t close = text.find('>', i);
            if (close == std::string::npos) {
                out += c;
                continue;
            }
            std::string tag = text.substr(i + 1, close - i - 1);
            for (auto &ch : tag) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (tag == "i" || tag == "b" || tag == "u" || tag == "s") out += "{\\" + tag + "1}";
            else if (tag == "/i" || tag == "/b" || tag == "/u" || tag == "/s") out += "{\\" + tag.substr(1) + "0}";
            else if (tag.rfind("font", 0) == 0) {
                const size_t hash = tag.find('#');
                if (hash != std::string::npos && hash + 7 <= tag.size()) {
                    std::string rgb = tag.substr(hash + 1, 6);
                    for (auto &ch : rgb) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    out += "{\\c&H" + rgb.substr(4, 2) + rgb.substr(2, 2) + rgb.substr(0, 2) + "&}";  // BGR
                }
            } else if (tag == "/font") {
                out += "{\\c}";
            }
            i = close;
            continue;
        }
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    return std::to_string(read_order) + ",0,Default,,0,0,0,," + out;
}

std::shared_ptr<const media::SubtitleCue> text_subtitle_cue(uint32_t f, const uint8_t *data, size_t size,
                                                            const char *encoding, int track, int64_t start_us,
                                                            int64_t length_us) {
    if (subtitle_kind(f) != media::SubtitleKind::Text || start_us == media::kNoTime) return nullptr;
    auto cue = std::make_shared<media::SubtitleCue>();
    cue->track = track;
    cue->start_us = start_us;
    cue->end_us = length_us > 0 ? start_us + length_us : media::kNoTime;
    // Demuxers often end text with a NUL.
    while (size > 0 && data[size - 1] == 0) --size;
    const std::string raw(reinterpret_cast<const char *>(data), size);

    if (f == kSubt) {
        const std::string text = subtitle_utf8(raw, encoding);
        cue->text = subrip_plain_text(text);
        // libass draws it with subtitle_ass_header(), its tags and placement ({\an8}) kept. It drops a
        // packet whose ReadOrder it has seen: each cue its own (its start in ms).
        if (!cue->text.empty()) cue->ass_events.push_back(subrip_ass_event(text, true, static_cast<int>(start_us / 1000)));
    } else if (f == kSsa) {
        const std::string event = subtitle_utf8(raw, encoding);
        cue->text = tidy_lines(media::ass_event_text(event));
        if (!event.empty()) cue->ass_events.push_back(event);
    } else if (f == kTx3g) {
        if (size < 2) return nullptr;
        const size_t len = static_cast<size_t>(data[0] << 8 | data[1]);
        if (2 + len > size) return nullptr;
        const uint8_t *t = data + 2;
        std::string text;
        if (len >= 2 && ((t[0] == 0xFE && t[1] == 0xFF) || (t[0] == 0xFF && t[1] == 0xFE))) {
            text = utf16_to_utf8(t + 2, len - 2, t[0] == 0xFE);
        } else {
            text = subtitle_utf8(std::string(reinterpret_cast<const char *>(t), len), nullptr);
        }
        cue->text = tidy_lines(text);
    } else {  // WebVTT
        std::string text;
        if (!wvtt_text(data, size, &text)) return nullptr;
        cue->text = tidy_lines(media::webvtt_plain_text(subtitle_utf8(text, "UTF-8")));
    }
    return with_ass_event(cue);
}

}  // namespace vplayer
