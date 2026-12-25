// SPDX-License-Identifier: GPL-3.0-or-later
#include "video_library.hpp"

#include "library.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <tuple>

namespace vplayer {
namespace {

bool is_alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool is_digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

// Digits at `at` (at most `max`): their value and how many there were (0 for none).
size_t digits(const std::string &s, size_t at, size_t max, int *value) {
    size_t n = 0;
    int v = 0;
    while (at + n < s.size() && n < max && is_digit(s[at + n])) v = v * 10 + (s[at + n++] - '0');
    if (at + n < s.size() && is_digit(s[at + n])) return 0;  // longer than that: a year, a resolution
    *value = v;
    return n;
}

// Where the episode mark starts in `name` (npos for none), and its numbers.
size_t find_episode(const std::string &name, int *season, int *episode) {
    for (size_t i = 0; i < name.size(); ++i) {
        if (i > 0 && is_alnum(name[i - 1])) continue;  // the mark starts a word
        // S01E02, s1e2, S01.E02, S01 E02
        if (lower(name[i]) == 's') {
            int s = 0, e = 0;
            const size_t ns = digits(name, i + 1, 2, &s);
            if (ns == 0) continue;
            size_t j = i + 1 + ns;
            if (j < name.size() && (name[j] == '.' || name[j] == ' ' || name[j] == '_' || name[j] == '-')) ++j;
            if (j >= name.size() || lower(name[j]) != 'e') continue;
            const size_t ne = digits(name, j + 1, 3, &e);
            if (ne == 0) continue;
            *season = s;
            *episode = e;
            return i;
        }
        // 1x02
        if (is_digit(name[i])) {
            int s = 0, e = 0;
            const size_t ns = digits(name, i, 2, &s);
            if (ns == 0 || i + ns >= name.size() || lower(name[i + ns]) != 'x') continue;
            const size_t ne = digits(name, i + ns + 1, 3, &e);
            if (ne < 2) continue;
            const size_t end = i + ns + 1 + ne;
            if (end < name.size() && is_alnum(name[end])) continue;
            *season = s;
            *episode = e;
            return i;
        }
    }
    return std::string::npos;
}

// "Show.Name_2019 - " → "Show Name 2019".
std::string clean(std::string s) {
    for (char &c : s)
        if (c == '.' || c == '_') c = ' ';
    std::string out;
    for (const char c : s) {
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '-' || out.back() == '(' || out.back() == '[')) out.pop_back();
    return out;
}

// "Season 1", "S01", "Staffel 2", "Saison 3": a season's folder.
bool is_season_folder(const std::string &name) {
    std::string l;
    for (const char c : name) l += lower(c);
    for (const char *p : {"season", "staffel", "saison", "temporada", "series"})
        if (l.rfind(p, 0) == 0) return true;
    int v = 0;
    return l.size() >= 2 && l[0] == 's' && digits(l, 1, 2, &v) == l.size() - 1;
}

std::string key_of(const std::string &title) {
    std::string k;
    for (const char c : title) k += lower(c);
    return k;
}

}  // namespace

bool parse_episode(const std::string &path, std::string *show, int *season, int *episode) {
    const size_t slash = path.rfind('/');
    const std::string name = display_name(slash == std::string::npos ? path : path.substr(slash + 1));
    const size_t at = find_episode(name, season, episode);
    if (at == std::string::npos) return false;
    *show = clean(name.substr(0, at));
    if (!show->empty()) return true;
    // Only the episode in the name: the folder names the show (the one above a season's folder).
    std::string folder = slash == std::string::npos ? std::string() : path.substr(0, slash);
    for (int up = 0; up < 2 && !folder.empty(); ++up) {
        const size_t s = folder.rfind('/');
        const std::string base = s == std::string::npos ? folder : folder.substr(s + 1);
        if (!is_season_folder(base)) {
            *show = clean(base);
            break;
        }
        folder = s == std::string::npos ? std::string() : folder.substr(0, s);
    }
    return !show->empty();
}

std::vector<VideoItem> group_videos(const std::vector<wnk::platform::FileEntry> &files) {
    struct Ep {
        int season, episode;
        const wnk::platform::FileEntry *file;
    };
    std::map<std::string, std::pair<std::string, std::vector<Ep>>> shows;  // key → title, episodes
    std::vector<const wnk::platform::FileEntry *> singles;
    for (const auto &f : files) {
        std::string show;
        int s = 0, e = 0;
        if (parse_episode(f.path, &show, &s, &e)) {
            auto &slot = shows[key_of(show)];
            if (slot.first.empty()) slot.first = show;
            slot.second.push_back({s, e, &f});
        } else {
            singles.push_back(&f);
        }
    }
    std::vector<VideoItem> out;
    for (auto &[key, val] : shows) {
        auto &eps = val.second;
        if (eps.size() < 2) {  // a lone episode: a video
            singles.push_back(eps.front().file);
            continue;
        }
        std::stable_sort(eps.begin(), eps.end(), [](const Ep &a, const Ep &b) {
            return std::tie(a.season, a.episode) < std::tie(b.season, b.episode);
        });
        VideoItem item;
        item.title = val.first;
        item.show = true;
        for (const auto &ep : eps) {
            item.files.push_back(*ep.file);
            item.numbers.emplace_back(ep.season, ep.episode);
            item.newest_s = std::max(item.newest_s, ep.file->modified_s);
        }
        out.push_back(std::move(item));
    }
    for (const auto *f : singles) {
        VideoItem item;
        item.title = display_name(f->name);
        item.files.push_back(*f);
        item.newest_s = f->modified_s;
        out.push_back(std::move(item));
    }
    std::stable_sort(out.begin(), out.end(), [](const VideoItem &a, const VideoItem &b) {
        return wnk::platform::natural_less(a.title, b.title);
    });
    return out;
}

}  // namespace vplayer
