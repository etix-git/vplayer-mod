// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/text_subtitles.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace vplayer {
namespace {

std::string lower(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> lines_of(const std::string &text) {
    std::vector<std::string> out;
    std::string line;
    std::istringstream in(text);
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

// "01:02:03,456", "01:02:03.456", "02:03.456", "0:01:02.34" (ASS centiseconds) → ms; -1 if not one.
int64_t parse_time(const std::string &s) {
    std::vector<int64_t> parts;
    int64_t v = 0, frac = 0, frac_digits = 0;
    bool digits = false, in_frac = false;
    for (const char c : s) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            digits = true;
            if (in_frac) {
                if (frac_digits < 3) {
                    frac = frac * 10 + (c - '0');
                    ++frac_digits;
                }
            } else {
                v = v * 10 + (c - '0');
            }
        } else if (c == ':' && !in_frac && digits) {
            parts.push_back(v);
            v = 0;
            digits = false;
        } else if ((c == ',' || c == '.') && !in_frac && digits) {
            in_frac = true;
        } else {
            return -1;
        }
    }
    if (!digits && !in_frac) return -1;
    parts.push_back(v);
    if (parts.size() < 2 || parts.size() > 3) return -1;
    while (frac_digits < 3) {
        frac *= 10;
        ++frac_digits;
    }
    int64_t ms = 0;
    for (const int64_t p : parts) ms = ms * 60 + p;
    return ms * 1000 + frac;
}

// Markup out: <i>, <font ...>, <c.yellow>, <v Name> and {\an8}-style blocks; entities decoded.
std::string plain(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '<') {
            const size_t end = s.find('>', i);
            if (end != std::string::npos) {
                i = end;
                continue;
            }
        }
        if (c == '{' && i + 1 < s.size() && s[i + 1] == '\\') {
            const size_t end = s.find('}', i);
            if (end != std::string::npos) {
                i = end;
                continue;
            }
        }
        if (c == '&') {
            static const std::pair<const char *, const char *> refs[] = {
                {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&nbsp;", " "}, {"&lrm;", ""}, {"&rlm;", ""}, {"&quot;", "\""}};
            bool done = false;
            for (const auto &[ref, to] : refs) {
                if (s.compare(i, std::char_traits<char>::length(ref), ref) == 0) {
                    out += to;
                    i += std::char_traits<char>::length(ref) - 1;
                    done = true;
                    break;
                }
            }
            if (done) continue;
        }
        out += c;
    }
    return out;
}

void add_cue(std::vector<TextCue> *out, int64_t start, int64_t end, const std::vector<std::string> &lines) {
    std::string text;
    for (const auto &l : lines) {
        const std::string t = trim(plain(l));
        if (t.empty()) continue;
        if (!text.empty()) text += '\n';
        text += t;
    }
    if (text.empty() || start < 0 || end <= start) return;
    out->push_back({start, end, std::move(text)});
}

// SubRip and WebVTT: a "start --> end" line, then the text up to a blank line.
std::vector<TextCue> parse_timed(const std::vector<std::string> &lines) {
    std::vector<TextCue> out;
    for (size_t i = 0; i < lines.size(); ++i) {
        const size_t arrow = lines[i].find("-->");
        if (arrow == std::string::npos) continue;
        const int64_t start = parse_time(trim(lines[i].substr(0, arrow)));
        std::string right = trim(lines[i].substr(arrow + 3));
        right = right.substr(0, right.find_first_of(" \t"));  // WebVTT cue settings after it
        const int64_t end = parse_time(right);
        std::vector<std::string> text;
        size_t k = i + 1;
        for (; k < lines.size() && !trim(lines[k]).empty() && lines[k].find("-->") == std::string::npos; ++k)
            text.push_back(lines[k]);
        add_cue(&out, start, end, text);
        i = k - 1;
    }
    return out;
}

// ASS/SSA: "Dialogue:" lines of [Events], their fields named by its "Format:" line.
std::vector<TextCue> parse_ass(const std::vector<std::string> &lines) {
    std::vector<TextCue> out;
    bool events = false;
    size_t n_fields = 10, at_start = 1, at_end = 2;  // the usual Format
    for (const auto &raw : lines) {
        const std::string line = trim(raw);
        if (!line.empty() && line.front() == '[') {
            events = lower(line) == "[events]";
            continue;
        }
        if (!events) continue;
        const std::string l = lower(line);
        if (l.rfind("format:", 0) == 0) {
            std::vector<std::string> names;
            std::istringstream in(l.substr(7));
            std::string f;
            while (std::getline(in, f, ',')) names.push_back(trim(f));
            if (names.empty() || names.back() != "text") continue;
            n_fields = names.size();
            for (size_t k = 0; k < names.size(); ++k) {
                if (names[k] == "start") at_start = k;
                if (names[k] == "end") at_end = k;
            }
            continue;
        }
        if (l.rfind("dialogue:", 0) != 0) continue;
        std::vector<std::string> fields;
        const std::string rest = line.substr(9);
        size_t from = 0;
        while (fields.size() + 1 < n_fields) {
            const size_t comma = rest.find(',', from);
            if (comma == std::string::npos) break;
            fields.push_back(trim(rest.substr(from, comma - from)));
            from = comma + 1;
        }
        if (fields.size() + 1 != n_fields) continue;
        std::string text = rest.substr(from);
        // A drawing ({\p1} ... ) is a shape, not words.
        const size_t p = text.find("\\p");
        if (p != std::string::npos && p + 2 < text.size() && text[p + 2] >= '1' && text[p + 2] <= '9') continue;
        std::vector<std::string> split;
        std::string cur;
        for (size_t k = 0; k < text.size(); ++k) {
            if (text[k] == '\\' && k + 1 < text.size() && (text[k + 1] == 'N' || text[k + 1] == 'n')) {
                split.push_back(cur);
                cur.clear();
                ++k;
            } else if (text[k] == '\\' && k + 1 < text.size() && text[k + 1] == 'h') {
                cur += ' ';
                ++k;
            } else {
                cur += text[k];
            }
        }
        split.push_back(cur);
        add_cue(&out, parse_time(fields[at_start]), parse_time(fields[at_end]), split);
    }
    return out;
}

}  // namespace

bool is_utf8(const std::string &s) {
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        size_t n;  // continuation bytes
        if (c < 0x80) n = 0;
        else if (c >= 0xC2 && c <= 0xDF) n = 1;
        else if (c >= 0xE0 && c <= 0xEF) n = 2;
        else if (c >= 0xF0 && c <= 0xF4) n = 3;
        else return false;
        if (i + n >= s.size() && n > 0) return false;
        for (size_t k = 1; k <= n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n + 1;
    }
    return true;
}

std::vector<TextCue> parse_text_subtitles(const std::string &name, const std::string &text_in) {
    std::string text = text_in;
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);
    const auto lines = lines_of(text);
    const std::string n = lower(name);
    const bool ass = (n.size() > 4 && (n.compare(n.size() - 4, 4, ".ass") == 0 || n.compare(n.size() - 4, 4, ".ssa") == 0)) ||
                     lower(text).find("[events]") != std::string::npos;
    std::vector<TextCue> out = ass ? parse_ass(lines) : parse_timed(lines);
    std::stable_sort(out.begin(), out.end(), [](const TextCue &a, const TextCue &b) { return a.start_ms < b.start_ms; });
    return out;
}

std::vector<size_t> cues_at(const std::vector<TextCue> &cues, int64_t ms) {
    // The cues that started by `ms`; of those, the last few may still show (overlaps are short).
    const auto it = std::upper_bound(cues.begin(), cues.end(), ms, [](int64_t t, const TextCue &c) { return t < c.start_ms; });
    std::vector<size_t> out;
    size_t i = static_cast<size_t>(it - cues.begin());
    for (size_t back = 0; i > 0 && back < 16; ++back) {
        --i;
        if (cues[i].end_ms > ms) out.push_back(i);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

}  // namespace vplayer
