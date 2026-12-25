// SPDX-License-Identifier: GPL-3.0-or-later
#include "music.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

#if VPLAYER_HAVE_LIBVLC
#include <vlc/vlc.h>
#endif

namespace vplayer {

namespace {

std::string lower(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string folder_of(const std::string &path) {
    const size_t s = path.rfind('/');
    return s == std::string::npos ? std::string() : path.substr(0, s);
}
std::string base(const std::string &path) {
    const size_t s = path.rfind('/');
    return s == std::string::npos ? path : path.substr(s + 1);
}

}  // namespace

std::string pick_cover(const std::vector<std::string> &images) {
    static const char *preferred[] = {"cover", "folder", "front", "albumart"};
    for (const char *p : preferred) {
        for (const auto &img : images) {
            const std::string n = lower(base(img));
            if (n.rfind(p, 0) == 0) return img;
        }
    }
    return images.size() == 1 ? images[0] : std::string();
}

std::vector<Album> build_albums(const std::vector<wnk::platform::FileEntry> &files) {
    std::map<std::string, Album> by_folder;
    std::map<std::string, std::vector<std::string>> images;
    for (const auto &f : files) {
        const std::string folder = folder_of(f.path);
        if (f.kind == wnk::platform::FileKind::Audio) {
            Album &a = by_folder[folder];
            a.folder = folder;
            a.tracks.push_back(f);
        } else if (f.kind == wnk::platform::FileKind::Image) {
            const std::string ext = lower(f.name.substr(f.name.rfind('.') + 1));
            if (ext == "jpg" || ext == "jpeg" || ext == "png") images[folder].push_back(f.path);
        }
    }
    std::vector<Album> out;
    for (auto &[folder, a] : by_folder) {
        a.title = base(folder);
        const std::string parent = folder_of(folder);
        a.artist = parent.empty() ? std::string() : base(parent);
        if (auto it = images.find(folder); it != images.end()) a.cover = pick_cover(it->second);
        std::sort(a.tracks.begin(), a.tracks.end(), [](const auto &x, const auto &y) {
            return wnk::platform::natural_less(x.name, y.name);
        });
        for (const auto &t : a.tracks) a.newest_s = std::max(a.newest_s, t.modified_s);
        out.push_back(std::move(a));
    }
    std::sort(out.begin(), out.end(), [](const Album &x, const Album &y) {
        if (x.artist != y.artist) return wnk::platform::natural_less(x.artist, y.artist);
        return wnk::platform::natural_less(x.title, y.title);
    });
    return out;
}

std::vector<Artist> group_artists(const std::vector<Album> &albums) {
    std::map<std::string, size_t> at;  // the name's index in out
    std::vector<Artist> out;
    for (size_t i = 0; i < albums.size(); ++i) {
        const std::string &name = albums[i].artist;
        if (name.empty()) continue;
        auto [it, added] = at.emplace(name, out.size());
        if (added) out.push_back({name, {}});
        out[it->second].albums.push_back(i);
    }
    std::stable_sort(out.begin(), out.end(), [](const Artist &a, const Artist &b) {
        return wnk::platform::natural_less(a.name, b.name);
    });
    return out;
}

std::vector<size_t> tag_order(const std::vector<TrackTags> &tags) {
    std::vector<size_t> order(tags.size());
    std::iota(order.begin(), order.end(), size_t{0});
    const bool numbered = !tags.empty() && std::all_of(tags.begin(), tags.end(), [](const TrackTags &t) { return t.number > 0; });
    if (numbered)
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return tags[a].number < tags[b].number; });
    return order;
}

const TrackTags *cached_tags(const TagCache &cache, const wnk::platform::FileEntry &f) {
    const auto it = cache.find(f.path);
    if (it == cache.end() || it->second.size != f.size || it->second.modified_s != f.modified_s) return nullptr;
    return &it->second.tags;
}

void cache_tags(TagCache *cache, const wnk::platform::FileEntry &f, TrackTags tags) {
    CachedTags &c = (*cache)[f.path];
    c.size = f.size;
    c.modified_s = f.modified_s;
    c.tags = std::move(tags);
}

// {"v":1,"t":{path:[size,date,title,artist,album,genre,number,length_ms]}}: short, for thousands.
std::string tag_cache_json(const TagCache &cache) {
    nlohmann::json t = nlohmann::json::object();
    for (const auto &[path, c] : cache)
        t[path] = {c.size, c.modified_s, c.tags.title, c.tags.artist, c.tags.album, c.tags.genre, c.tags.number,
                   c.tags.duration_ms};
    return nlohmann::json{{"v", 1}, {"t", std::move(t)}}.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

TagCache tag_cache_from_json(const std::string &text) {
    TagCache out;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("v", 0) != 1) return out;
    const auto t = j.find("t");
    if (t == j.end() || !t->is_object()) return out;
    for (const auto &[path, x] : t->items()) {
        if (!x.is_array() || x.size() != 8 || !x[0].is_number_integer() || !x[1].is_number_integer() ||
            !x[6].is_number_integer() || !x[7].is_number_integer())
            continue;
        bool strings = true;
        for (int k = 2; k < 6; ++k) strings = strings && x[k].is_string();
        if (!strings) continue;
        CachedTags c;
        c.size = x[0].get<int64_t>();
        c.modified_s = x[1].get<int64_t>();
        c.tags.title = x[2].get<std::string>();
        c.tags.artist = x[3].get<std::string>();
        c.tags.album = x[4].get<std::string>();
        c.tags.genre = x[5].get<std::string>();
        c.tags.number = x[6].get<int>();
        c.tags.duration_ms = x[7].get<int64_t>();
        out.emplace(path, std::move(c));
    }
    return out;
}

TagCache load_tag_cache(const std::string &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    TagCache cache = tag_cache_from_json(ss.str());
    if (cache.size() > kTagCacheMax) cache.clear();
    return cache;
}

bool save_tag_cache(const std::string &file, const TagCache &cache) {
    const std::string tmp = file + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << tag_cache_json(cache);
        if (!out.flush()) return false;
    }
    return std::rename(tmp.c_str(), file.c_str()) == 0;
}

std::vector<std::string> split_genres(const std::string &genre) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= genre.size()) {
        size_t end = genre.find(';', at);
        if (end == std::string::npos) end = genre.size();
        size_t a = at, b = end;
        while (a < b && std::isspace(static_cast<unsigned char>(genre[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(genre[b - 1]))) --b;
        if (b > a) out.push_back(genre.substr(a, b - a));
        at = end + 1;
    }
    return out;
}

std::vector<Genre> group_genres(const std::vector<Album> &albums, const TagCache &cache) {
    std::map<std::string, size_t> at;  // lower-case name → index in out
    std::vector<Genre> out;
    for (size_t a = 0; a < albums.size(); ++a) {
        const auto &tracks = albums[a].tracks;
        std::vector<TrackTags> tags(tracks.size());
        for (size_t k = 0; k < tracks.size(); ++k)
            if (const TrackTags *t = cached_tags(cache, tracks[k])) tags[k] = *t;
        for (const size_t k : tag_order(tags)) {
            for (const auto &name : split_genres(tags[k].genre)) {
                auto [it, added] = at.emplace(lower(name), out.size());
                if (added) out.push_back({name, {}});
                auto &list = out[it->second].tracks;
                if (list.empty() || list.back() != std::make_pair(a, k)) list.emplace_back(a, k);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Genre &x, const Genre &y) {
        return wnk::platform::natural_less(lower(x.name), lower(y.name));
    });
    return out;
}

#if VPLAYER_HAVE_LIBVLC

std::vector<TrackTags> read_tags(libvlc_instance_t *vlc, const std::vector<std::string> &paths,
                                 const std::function<bool()> &stop) {
    std::vector<TrackTags> out(paths.size());
    if (vlc == nullptr) return out;
    auto meta = [](libvlc_media_t *m, libvlc_meta_t k) {
        char *v = libvlc_media_get_meta(m, k);
        std::string s = v ? v : "";
        if (v) libvlc_free(v);
        return s;
    };
    for (size_t i = 0; i < paths.size(); ++i) {
        if (stop && stop()) break;
        libvlc_media_t *m = libvlc_media_new_path(vlc, paths[i].c_str());
        if (m == nullptr) continue;
        libvlc_media_parse_with_options(m, libvlc_media_parse_local, 2000);
        for (int k = 0; k < 220 && libvlc_media_get_parsed_status(m) == 0 && !(stop && stop()); ++k)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        TrackTags &t = out[i];
        t.title = meta(m, libvlc_meta_Title);
        t.artist = meta(m, libvlc_meta_Artist);
        t.album = meta(m, libvlc_meta_Album);
        t.genre = meta(m, libvlc_meta_Genre);
        t.number = std::atoi(meta(m, libvlc_meta_TrackNumber).c_str());
        const libvlc_time_t d = libvlc_media_get_duration(m);
        t.duration_ms = d > 0 ? d : 0;
        // libVLC names untagged files after themselves: no real title then.
        if (t.title == paths[i].substr(paths[i].rfind('/') + 1)) t.title.clear();
        libvlc_media_release(m);
    }
    return out;
}
#else

std::vector<TrackTags> read_tags(libvlc_instance_t *, const std::vector<std::string> &paths,
                                 const std::function<bool()> &) {
    return std::vector<TrackTags>(paths.size());
}
#endif

}  // namespace vplayer
