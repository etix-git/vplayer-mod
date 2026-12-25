// SPDX-License-Identifier: GPL-3.0-or-later
#include "network.hpp"
#include "kit_compat/image_kinds.hpp"
#include "tr.hpp"
#include "vlc_engine.hpp"

#include "wnk/log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <thread>

#if VPLAYER_HAVE_LIBVLC
#include <vlc/vlc.h>
#endif

namespace vplayer {

namespace {

constexpr const char *kCat = "network";
constexpr const char *kSavedKey = "net.places";

std::string lower(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string percent_decode(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

void sort_entries(std::vector<NetEntry> *v) { sort_net_entries(v, SortMode::Name); }

bool all_digits(const std::string &s, size_t at, size_t n) {
    if (at + n > s.size()) return false;
    for (size_t i = at; i < at + n; ++i)
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    return true;
}

int num(const std::string &s, size_t at, size_t n) { return std::atoi(s.substr(at, n).c_str()); }

}  // namespace

void sort_net_entries(std::vector<NetEntry> *v, SortMode mode) {
    std::stable_sort(v->begin(), v->end(), [mode](const NetEntry &a, const NetEntry &b) {
        const bool fa = a.kind == NetEntry::Kind::Folder || a.kind == NetEntry::Kind::Server;
        const bool fb = b.kind == NetEntry::Kind::Folder || b.kind == NetEntry::Kind::Server;
        if (fa != fb) return fa;
        if (mode != SortMode::Name && a.date_s != b.date_s) {
            if (a.date_s == 0 || b.date_s == 0) return b.date_s == 0;  // undated last
            return mode == SortMode::Newest ? a.date_s > b.date_s : a.date_s < b.date_s;
        }
        return wnk::platform::natural_less(a.name, b.name);
    });
}

bool net_has_dates(const std::vector<NetEntry> &entries) {
    return std::any_of(entries.begin(), entries.end(),
                       [](const NetEntry &e) { return e.kind != NetEntry::Kind::Server && e.date_s > 0; });
}

int64_t parse_dlna_date(const std::string &text) {
    std::string s = text;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (!all_digits(s, 0, 4)) return 0;
    std::tm t{};
    t.tm_year = num(s, 0, 4) - 1900;
    t.tm_mon = 0;
    t.tm_mday = 1;
    size_t at = 4;
    if (at < s.size()) {
        if (s[at] != '-' || !all_digits(s, at + 1, 2)) return 0;
        t.tm_mon = num(s, at + 1, 2) - 1;
        at += 3;
        if (at < s.size()) {
            if (s[at] != '-' || !all_digits(s, at + 1, 2)) return 0;
            t.tm_mday = num(s, at + 1, 2);
            at += 3;
        }
    }
    int64_t offset_s = 0;
    if (at < s.size()) {
        if ((s[at] != 'T' && s[at] != ' ') || !all_digits(s, at + 1, 2) || at + 3 >= s.size() || s[at + 3] != ':' ||
            !all_digits(s, at + 4, 2))
            return 0;
        t.tm_hour = num(s, at + 1, 2);
        t.tm_min = num(s, at + 4, 2);
        at += 6;
        if (at < s.size() && s[at] == ':') {
            if (!all_digits(s, at + 1, 2)) return 0;
            t.tm_sec = num(s, at + 1, 2);
            at += 3;
        }
        if (at < s.size() && s[at] == '.') {  // fractions of a second
            ++at;
            while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) ++at;
        }
        if (at < s.size() && s[at] == 'Z') {
            ++at;
        } else if (at < s.size() && (s[at] == '+' || s[at] == '-')) {
            const int sign = s[at] == '-' ? -1 : 1;
            if (!all_digits(s, at + 1, 2)) return 0;
            int h = num(s, at + 1, 2), m = 0;
            at += 3;
            if (at < s.size() && s[at] == ':') ++at;
            if (all_digits(s, at, 2)) {
                m = num(s, at, 2);
                at += 2;
            }
            offset_s = sign * (h * 3600 + m * 60);
        }
        if (at != s.size()) return 0;
    }
    if (t.tm_mon < 0 || t.tm_mon > 11 || t.tm_mday < 1 || t.tm_mday > 31 || t.tm_hour > 23 || t.tm_min > 59 ||
        t.tm_sec > 60 || t.tm_year < 70)  // before 1970: not a file's date
        return 0;
    const int64_t utc = static_cast<int64_t>(timegm(&t));
    return utc - offset_s;
}

// ---- helpers ----

std::string mrl_protocol(const std::string &mrl) {
    const size_t p = mrl.find("://");
    if (p == std::string::npos) return "FILE";
    std::string s = lower(mrl.substr(0, p));
    if (s == "upnp") return "DLNA";
    for (auto &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string mrl_display_name(const std::string &mrl) {
    const size_t p = mrl.find("://");
    std::string rest = p == std::string::npos ? mrl : mrl.substr(p + 3);
    while (!rest.empty() && rest.back() == '/') rest.pop_back();
    const size_t q = rest.find_first_of("?#");
    if (q != std::string::npos) rest.resize(q);
    const size_t slash = rest.rfind('/');
    std::string name = slash == std::string::npos ? rest : rest.substr(slash + 1);
    const size_t at = name.rfind('@');  // user@host at a server's root
    if (slash == std::string::npos && at != std::string::npos) name = name.substr(at + 1);
    return percent_decode(name);
}

std::string mrl_parent(const std::string &mrl) {
    const size_t p = mrl.find("://");
    if (p == std::string::npos) return {};
    std::string s = mrl;
    while (s.size() > p + 3 && s.back() == '/') s.pop_back();
    const size_t slash = s.rfind('/');
    if (slash == std::string::npos || slash < p + 3) return {};  // a server's root
    return s.substr(0, slash + 1);
}

bool looks_like_url(const std::string &text) {
    const size_t p = text.find("://");
    if (p == std::string::npos || p == 0 || p + 3 >= text.size()) return false;
    for (size_t i = 0; i < p; ++i) {
        const char c = text[i];
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '-' && c != '.') return false;
    }
    return text.find(' ') == std::string::npos;
}

NetEntry::Kind net_kind(const std::string &name, bool folder) {
    if (folder) return NetEntry::Kind::Folder;
    switch (compat::file_kind(name)) {  // KIT-GAP(image-ext)
        case wnk::platform::FileKind::Video: return NetEntry::Kind::Video;
        case wnk::platform::FileKind::Audio: return NetEntry::Kind::Audio;
        case wnk::platform::FileKind::Subtitle: return NetEntry::Kind::Subtitle;
        case wnk::platform::FileKind::Image: return NetEntry::Kind::Image;
        case wnk::platform::FileKind::Playlist: return NetEntry::Kind::Other;
        default: break;
    }
    // DLNA servers name items by title, without an extension: playable as media.
    return name.find('.') == std::string::npos ? NetEntry::Kind::Media : NetEntry::Kind::Other;
}

wnk::platform::FileEntry to_file_entry(const NetEntry &e) {
    wnk::platform::FileEntry f;
    f.name = e.name;
    f.path = e.mrl;
    f.kind = e.kind == NetEntry::Kind::Audio   ? wnk::platform::FileKind::Audio
             : e.kind == NetEntry::Kind::Image ? wnk::platform::FileKind::Image
                                               : wnk::platform::FileKind::Video;
    f.modified_s = e.date_s;
    return f;
}

std::string location_name(const std::string &location) {
    if (location.find("://") != std::string::npos) return mrl_display_name(location);
    return location.substr(location.rfind('/') + 1);
}

// ---- launch parameters ----

LaunchQueue parse_launch_queue(const std::string &params_json) {
    LaunchQueue out;
    const auto j = nlohmann::json::parse(params_json, nullptr, false);
    if (!j.is_object()) return out;
    if (auto it = j.find("group"); it != j.end() && it->is_string()) out.group = it->get<std::string>();
    const auto play = j.find("play");
    const auto list = j.find("queue");
    if (play == j.end() || !play->is_string() || list == j.end() || !list->is_array()) return out;
    const std::string current = play->get<std::string>();
    std::vector<wnk::platform::FileEntry> queue;
    for (const auto &x : *list) {
        std::string url, title;
        if (x.is_string()) {
            url = x.get<std::string>();
        } else if (x.is_object()) {
            if (auto u = x.find("url"); u != x.end() && u->is_string()) url = u->get<std::string>();
            if (auto t = x.find("title"); t != x.end() && t->is_string()) title = t->get<std::string>();
        }
        if (url.empty()) continue;
        wnk::platform::FileEntry e;
        e.path = url;
        const std::string file = location_name(url);
        e.name = title.empty() ? file : title;
        // By the file name, not the URL: a query ("?link=...&play") hides the extension.
        e.kind = wnk::platform::file_kind(file);
        queue.push_back(std::move(e));
    }
    size_t index = queue.size();
    if (auto it = j.find("index"); it != j.end() && it->is_number_integer()) {
        const auto n = it->get<int64_t>();
        if (n >= 0 && static_cast<uint64_t>(n) < queue.size() && queue[static_cast<size_t>(n)].path == current)
            index = static_cast<size_t>(n);
    }
    for (size_t i = 0; index == queue.size() && i < queue.size(); ++i)
        if (queue[i].path == current) index = i;
    if (index == queue.size()) return out;  // "play" is not in the list
    out.queue = std::move(queue);
    out.index = index;
    return out;
}

LaunchQueue parse_payload_launch(const std::string &params_json) {
    LaunchQueue out;
    const auto j = nlohmann::json::parse(params_json, nullptr, false);
    if (!j.is_object()) return out;
    const auto payload = j.find("payload");
    if (payload == j.end() || !payload->is_array()) return out;
    size_t start = 0;
    for (const char *key : {"startIndex", "index"}) {
        if (auto it = j.find(key); it != j.end() && it->is_number_integer() && it->get<int64_t>() > 0) {
            start = static_cast<size_t>(it->get<int64_t>());
            break;
        }
    }
    auto text = [](const nlohmann::json &o, const char *key) {
        const auto it = o.find(key);
        return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    struct Item {
        wnk::platform::FileEntry entry;
        int64_t at_ms = -1;
        std::string subtitle;
    };
    std::vector<Item> items;
    size_t first = SIZE_MAX;  // the one to start, among `items`
    for (size_t i = 0; i < payload->size(); ++i) {
        const auto &x = (*payload)[i];
        if (!x.is_object()) continue;
        std::string path = text(x, "fullPath");
        if (path.empty()) continue;
        std::string type = text(x, "mediaType");
        for (char &c : type) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (path.rfind("file://", 0) == 0) path = percent_decode(path.substr(7));
        Item item;
        auto &e = item.entry;
        e.path = path;
        // "fileName": Lampa's is the file's path in the torrent ("Show.S01/Show.S01E03.mkv").
        std::string name = text(x, "fileName");
        name = name.substr(name.find_last_of('/') == std::string::npos ? 0 : name.find_last_of('/') + 1);
        e.name = name.empty() ? location_name(path) : name;
        if (type == "PHOTO" || type == "IMAGE") e.kind = wnk::platform::FileKind::Image;
        else if (type == "AUDIO" || type == "MUSIC") e.kind = wnk::platform::FileKind::Audio;
        else if (type == "VIDEO") e.kind = wnk::platform::FileKind::Video;
        else e.kind = compat::file_kind(e.name);  // KIT-GAP(image-ext)
        if (auto it = x.find("lastPlayPosition"); it != x.end() && it->is_number() && it->get<double>() > 0)
            item.at_ms = static_cast<int64_t>(it->get<double>() * 1000);
        item.subtitle = text(x, "subtitle");
        if (first == SIZE_MAX && i >= start) first = items.size();
        items.push_back(std::move(item));
    }
    if (items.empty()) return out;
    const bool past_end = first == SIZE_MAX;  // "startIndex" past the end: the first, from its start
    if (past_end) first = 0;
    // The start's kind picks the screen: pictures go to the viewer, the rest to the player.
    out.pictures = items[first].entry.kind == wnk::platform::FileKind::Image;
    for (size_t i = 0; i < items.size(); ++i) {
        auto &it = items[i];
        if ((it.entry.kind == wnk::platform::FileKind::Image) != out.pictures) continue;
        if (i == first) {
            out.index = out.queue.size();
            if (!out.pictures && !past_end) out.at_ms = it.at_ms;
        }
        if (!out.pictures && !it.subtitle.empty()) out.subtitles.emplace_back(it.entry.path, std::move(it.subtitle));
        out.queue.push_back(std::move(it.entry));
    }
    return out;
}

// ---- saved places ----

std::string saved_places_json(const SavedPlaces &places) {
    nlohmann::json j;
    j["servers"] = nlohmann::json::array();
    for (const auto &s : places.servers) j["servers"].push_back({{"name", s.name}, {"mrl", s.mrl}});
    j["urls"] = places.urls;
    return j.dump();
}

SavedPlaces saved_places_from_json(const std::string &text) {
    SavedPlaces p;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return p;
    if (auto it = j.find("servers"); it != j.end() && it->is_array()) {
        for (const auto &s : *it) {
            if (!s.is_object() || !s.contains("mrl") || !s["mrl"].is_string()) continue;
            NetEntry e;
            e.mrl = s["mrl"].get<std::string>();
            e.name = s.contains("name") && s["name"].is_string() ? s["name"].get<std::string>() : mrl_display_name(e.mrl);
            e.kind = NetEntry::Kind::Server;
            e.detail = tr("{protocol} · saved", {{"protocol", mrl_protocol(e.mrl)}});
            p.servers.push_back(std::move(e));
        }
    }
    if (auto it = j.find("urls"); it != j.end() && it->is_array()) {
        for (const auto &u : *it)
            if (u.is_string() && p.urls.size() < 10) p.urls.push_back(u.get<std::string>());
    }
    return p;
}

void remember_url(SavedPlaces *places, const std::string &url) {
    auto &u = places->urls;
    u.erase(std::remove(u.begin(), u.end(), url), u.end());
    u.insert(u.begin(), url);
    if (u.size() > 10) u.resize(10);
}

SavedPlaces load_saved_places(wnk::storage::KeyValueStore *store) {
    if (store == nullptr) return {};
    wnk::storage::Entry e;
    if (store->get(kSavedKey, &e) != wnk::storage::Status::Ok) return {};
    return saved_places_from_json(e.value);
}

bool save_saved_places(wnk::storage::KeyValueStore *store, const SavedPlaces &places) {
    return store != nullptr && store->put(kSavedKey, saved_places_json(places)).status == wnk::storage::Status::Ok;
}

// ---- browsers ----

namespace {

// Made-up servers for builds without libVLC.
class DemoBrowser final : public NetworkBrowser {
 public:
    std::vector<NetEntry> servers() override {
        return {{"Living room NAS", "smb://nas/", NetEntry::Kind::Server,
                 tr("{protocol} · found on this network", {{"protocol", "SMB"}})},
                {"Media server", "upnp://demo/", NetEntry::Kind::Server, tr("DLNA media server")}};
    }
    bool list(const std::string &mrl, std::vector<NetEntry> *out, std::string *error,
              const wnk::async::CancellationToken &) override {
        out->clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        auto add = [&](const std::string &name, bool folder, int64_t date_s = 0) {
            NetEntry e{name, mrl + name + (folder ? "/" : ""), net_kind(name, folder), {}};
            e.date_s = date_s;
            out->push_back(std::move(e));
        };
        // Shares carry no date; SMB, NFS, SFTP and FTP (MLSD) entries carry their modified time.
        if (mrl == "smb://nas/") {
            add("Films", true);
            add("Series", true);
            add("Music", true);
        } else if (mrl == "smb://nas/Films/") {
            add("Big Buck Bunny.mkv", false, 1700000000);   // 2023-11-14
            add("Sintel.mkv", false, 1650000000);           // 2022-04-15
            add("Tears of Steel.mp4", false, 1720000000);   // 2024-07-03
            add("Sintel.srt", false, 1650000100);
        } else if (mrl == "smb://nas/Series/") {  // only folders, dated: sortable by date too
            add("Season 1", true, 1600000000);  // 2020-09-13
            add("Season 2", true, 1690000000);  // 2023-07-22
        } else if (mrl == "upnp://demo/") {
            add("Videos", true);
            add("Music", true);
        } else if (mrl == "upnp://demo/Videos/") {  // DLNA items carry dates (made up here)
            add("Big Buck Bunny.mkv", false, 1210550400);   // 2008-05-12
            add("Sintel.mkv", false, 1285891200);           // 2010-10-01
            add("Tears of Steel.mp4", false, 1348704000);   // 2012-09-27
            add("Cosmos Laundromat.mp4", false, 1438387200);  // 2015-08-01
            add("Elephants Dream.avi", false);              // no date
        } else if (mrl.rfind("smb://locked/", 0) == 0) {
            *error = tr("Sign-in needed");
            return false;
        }
        sort_entries(out);
        return true;
    }
};

#if VPLAYER_HAVE_LIBVLC

std::string take(char *s) {
    std::string out = s ? s : "";
    if (s) libvlc_free(s);
    return out;
}

}  // namespace

bool list_network_folder(libvlc_instance_t *vlc_, const std::string &mrl, std::vector<NetEntry> *out, std::string *error,
                         const wnk::async::CancellationToken &cancel, bool interact, bool show_all) {
    out->clear();
    libvlc_media_t *m = libvlc_media_new_location(vlc_, mrl.c_str());
    if (m == nullptr) {
        *error = tr("libVLC cannot open this address");
        return false;
    }
    // Network access, and dialogs (sign-in) allowed; cancellable.
    // Every file: VLC's list without its subtitle and picture types (an empty value would mean its
    // default), and subtitle files listed rather than attached to the videos they match.
    if (show_all) {
        libvlc_media_add_option(m, ":ignore-filetypes=db,nfo,ini,sfv,txt,cue");
        libvlc_media_add_option(m, ":no-sub-autodetect-file");
    }
    const auto flags = static_cast<libvlc_media_parse_flag_t>(libvlc_media_parse_network |
                                                              (interact ? libvlc_media_do_interact : 0));
    // No limit from libVLC (0): its clock would run while the viewer types a password.
    libvlc_media_parse_with_options(m, flags, 0);
    ListDeadline deadline(30000);
    auto checked = std::chrono::steady_clock::now();
    libvlc_media_parsed_status_t st = static_cast<libvlc_media_parsed_status_t>(0);
    for (;;) {
        st = libvlc_media_get_parsed_status(m);
        if (st != 0) break;
        if (cancel.cancelled()) {
            libvlc_media_parse_stop(m);
            libvlc_media_release(m);
            *error = tr("cancelled");
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const auto now = std::chrono::steady_clock::now();
        const auto step = std::chrono::duration_cast<std::chrono::milliseconds>(now - checked).count();
        checked = now;
        if (deadline.passed(static_cast<int>(step), questions_open > 0)) {
            libvlc_media_parse_stop(m);
            st = libvlc_media_parsed_status_timeout;
            break;
        }
    }
    libvlc_media_list_t *subs = libvlc_media_subitems(m);
    const int n = subs ? libvlc_media_list_count(subs) : 0;
    size_t dated = 0;
    if (subs != nullptr) {
        libvlc_media_list_lock(subs);
        for (int i = 0; i < n; ++i) {
            libvlc_media_t *s = libvlc_media_list_item_at_index(subs, i);
            if (s == nullptr) continue;
            NetEntry e;
            e.mrl = take(libvlc_media_get_mrl(s));
            const std::string title = take(libvlc_media_get_meta(s, libvlc_meta_Title));
            const std::string from_mrl = mrl_display_name(e.mrl);
            e.name = title.empty() ? from_mrl : title;
            const libvlc_media_type_t t = libvlc_media_get_type(s);
            const bool folder = t == libvlc_media_type_directory;
            // The extension decides what a file is: take it from the MRL when the title has none.
            e.kind = net_kind(e.name.find('.') != std::string::npos || folder ? e.name : from_mrl, folder);
            if (t == libvlc_media_type_disc) e.kind = NetEntry::Kind::Media;
            // The listing's modified time (SMB, NFS, SFTP, FTP with MLSD, file://: our libVLC patch
            // 0012), else a DLNA item's dc:date (VLC's upnp module keeps it as the Date meta).
            uint64_t mtime = 0;
            if (libvlc_media_get_filestat(s, libvlc_media_filestat_mtime, &mtime) == 1 && mtime > 0 &&
                mtime < static_cast<uint64_t>(INT64_MAX))
                e.date_s = static_cast<int64_t>(mtime);
            else
                e.date_s = parse_dlna_date(take(libvlc_media_get_meta(s, libvlc_meta_Date)));
            if (e.date_s > 0) ++dated;
            // VLC's listing leaves subtitle files out and attaches them to the videos they go with.
            libvlc_media_slave_t **slaves = nullptr;
            const unsigned ns = libvlc_media_slaves_get(s, &slaves);
            for (unsigned k = 0; k < ns; ++k)
                if (slaves[k]->i_type == libvlc_media_slave_type_subtitle && slaves[k]->psz_uri != nullptr)
                    e.subtitles.emplace_back(slaves[k]->psz_uri);
            if (ns > 0) libvlc_media_slaves_release(slaves, ns);
            libvlc_media_release(s);
            if (!e.mrl.empty()) out->push_back(std::move(e));
        }
        libvlc_media_list_unlock(subs);
        libvlc_media_list_release(subs);
    }
    libvlc_media_release(m);
    if (out->empty() && st != libvlc_media_parsed_status_done) {
        *error = st == libvlc_media_parsed_status_timeout ? tr("the server did not answer in time")
                                                          : tr("the folder could not be read (address, sign-in or share name?)");
        return false;
    }
    sort_entries(out);
    WNK_LOGI(kCat, "list %s: %zu entries, %zu dated", loggable(mrl).c_str(), out->size(), dated);
    return true;
}

std::vector<std::string> find_sidecar_subtitles(libvlc_instance_t *vlc, const std::string &video_mrl,
                                                const wnk::async::CancellationToken &cancel) {
    std::vector<std::string> out;
    const std::string folder = mrl_parent(video_mrl);
    if (vlc == nullptr || folder.empty()) return out;
    std::vector<NetEntry> entries;
    std::string error;
    // No questions: the file plays already, so VLC holds whatever sign-in it took.
    if (!list_network_folder(vlc, folder, &entries, &error, cancel, false)) return out;
    const std::string video = mrl_display_name(video_mrl);
    for (const auto &e : entries)
        if (mrl_display_name(e.mrl) == video) out = e.subtitles;
    WNK_LOGI(kCat, "%s: %zu subtitle file(s) beside it", video.c_str(), out.size());
    return out;
}

namespace {

class VlcBrowser final : public NetworkBrowser {
 public:
    explicit VlcBrowser(libvlc_instance_t *vlc) : vlc_(vlc) {
        libvlc_media_discoverer_description_t **list = nullptr;
        const ssize_t n = libvlc_media_discoverer_list_get(vlc_, libvlc_media_discoverer_lan, &list);
        for (ssize_t i = 0; i < n; ++i) {
            const std::string name = list[i]->psz_name ? list[i]->psz_name : "";
            libvlc_media_discoverer_t *md = libvlc_media_discoverer_new(vlc_, name.c_str());
            if (md == nullptr) continue;
            if (libvlc_media_discoverer_start(md) != 0) {
                libvlc_media_discoverer_release(md);
                continue;
            }
            WNK_LOGI(kCat, "discovery: %s (%s)", name.c_str(), list[i]->psz_longname ? list[i]->psz_longname : "");
            discoverers_.push_back({name, md});
        }
        if (n > 0) libvlc_media_discoverer_list_release(list, static_cast<size_t>(n));
    }
    ~VlcBrowser() override {
        for (auto &d : discoverers_) {
            libvlc_media_discoverer_stop(d.md);
            libvlc_media_discoverer_release(d.md);
        }
    }

    std::vector<NetEntry> servers() override {
        std::lock_guard<std::mutex> lock(mu_);
        std::vector<NetEntry> out;
        for (auto &d : discoverers_) {
            libvlc_media_list_t *ml = libvlc_media_discoverer_media_list(d.md);
            if (ml == nullptr) continue;
            libvlc_media_list_lock(ml);
            const int n = libvlc_media_list_count(ml);
            for (int i = 0; i < n; ++i) {
                libvlc_media_t *m = libvlc_media_list_item_at_index(ml, i);
                if (m == nullptr) continue;
                NetEntry e;
                e.mrl = take(libvlc_media_get_mrl(m));
                e.name = take(libvlc_media_get_meta(m, libvlc_meta_Title));
                if (e.name.empty()) e.name = mrl_display_name(e.mrl);
                e.kind = NetEntry::Kind::Server;
                const std::string proto = mrl_protocol(e.mrl);
                e.detail = proto == "DLNA" ? tr("DLNA media server") : tr("{protocol} · found on this network", {{"protocol", proto}});
                libvlc_media_release(m);
                if (!e.mrl.empty()) out.push_back(std::move(e));
            }
            libvlc_media_list_unlock(ml);
            libvlc_media_list_release(ml);
        }
        sort_entries(&out);
        out.erase(std::unique(out.begin(), out.end(), [](const NetEntry &a, const NetEntry &b) { return a.mrl == b.mrl; }),
                  out.end());
        return out;
    }

    bool list(const std::string &mrl, std::vector<NetEntry> *out, std::string *error,
              const wnk::async::CancellationToken &cancel) override {
        return list_network_folder(vlc_, mrl, out, error, cancel);
    }

 private:
    struct Discoverer {
        std::string name;
        libvlc_media_discoverer_t *md;
    };
    libvlc_instance_t *vlc_;
    std::mutex mu_;
    std::vector<Discoverer> discoverers_;
};

#endif

}  // namespace

std::unique_ptr<NetworkBrowser> make_network_browser(libvlc_instance_t *vlc) {
#if VPLAYER_HAVE_LIBVLC
    if (vlc != nullptr) return std::make_unique<VlcBrowser>(vlc);
#else
    (void)vlc;
#endif
    return std::make_unique<DemoBrowser>();
}

#if !VPLAYER_HAVE_LIBVLC
bool list_network_folder(libvlc_instance_t *, const std::string &, std::vector<NetEntry> *out, std::string *error,
                         const wnk::async::CancellationToken &, bool, bool) {
    out->clear();
    *error = tr("no libVLC in this build");
    return false;
}

std::vector<std::string> find_sidecar_subtitles(libvlc_instance_t *, const std::string &,
                                                const wnk::async::CancellationToken &) {
    return {};
}
#endif

}  // namespace vplayer
