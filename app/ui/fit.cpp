// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/fit.hpp"

#include <algorithm>
#include <limits>

namespace vplayer::ui {

namespace {

// Where each UTF-8 character starts, and the text's end.
std::vector<size_t> char_starts(const std::string &s) {
    std::vector<size_t> out;
    for (size_t i = 0; i < s.size(); ++i)
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) out.push_back(i);
    out.push_back(s.size());
    return out;
}

}  // namespace

std::string fit_middle(const std::string &text, float width, const std::function<float(std::string_view)> &measure) {
    if (measure(text) <= width) return text;
    static const std::string kEllipsis = "\xE2\x80\xA6";
    const std::vector<size_t> at = char_starts(text);
    const size_t chars = at.size() - 1;
    // `keep` characters around the ellipsis: the start gets the bigger half.
    auto make = [&](size_t keep) {
        const size_t head = (keep + 1) / 2, tail = keep / 2;
        return text.substr(0, at[head]) + kEllipsis + text.substr(at[chars - tail]);
    };
    size_t lo = 0, hi = chars - 1;  // lo fits (or is the least there is); find the most that fits
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (measure(make(mid)) <= width) lo = mid; else hi = mid - 1;
    }
    return make(lo);
}

std::vector<size_t> button_rows(const std::vector<float> &widths, float gap, float room) {
    const size_t n = widths.size();
    auto span = [&](size_t a, size_t b) {  // buttons [a, b) in one row
        float w = 0;
        for (size_t i = a; i < b; ++i) w += widths[i];
        return b > a ? w + gap * static_cast<float>(b - a - 1) : 0.0f;
    };
    if (span(0, n) <= room) return {n};
    constexpr size_t kMaxButtons = 6;
    if (n < 2 || n > kMaxButtons) return {};
    std::vector<size_t> best;
    float best_w = std::numeric_limits<float>::max();
    auto consider = [&](std::vector<size_t> cuts) {  // row ends, the last n
        float widest = 0;
        size_t from = 0;
        for (const size_t to : cuts) {
            widest = std::max(widest, span(from, to));
            from = to;
        }
        if (widest > room || widest >= best_w) return;
        best_w = widest;
        best.clear();
        from = 0;
        for (const size_t to : cuts) {
            best.push_back(to - from);
            from = to;
        }
    };
    // Fuller rows first on a tie: the last row, the kit's (Cancel), the shortest.
    for (size_t a = n - 1; a >= 1; --a) consider({a, n});
    if (!best.empty()) return best;
    for (size_t a = n - 2; a >= 1; --a)
        for (size_t b = n - 1; b > a; --b) consider({a, b, n});
    return best;
}

}  // namespace vplayer::ui
