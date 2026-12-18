// SPDX-License-Identifier: GPL-3.0-or-later
#include "library.hpp"

#include "tr.hpp"

#include "wnk/platform/process.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace vplayer {

namespace platform = wnk::platform;

namespace {

// "sr0": a CD/DVD drive, by the kernel's name for it.
bool is_optical_name(const std::string &name) {
    return name.size() > 2 && name.compare(0, 2, "sr") == 0 &&
           std::all_of(name.begin() + 2, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

// The last part of a path: "sda1" for "/tmp/usb/sda/sda1".
std::string last_part(const std::string &path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

}  // namespace

bool is_disc_volume(const platform::RemovableVolume &v) {
    return v.path.rfind("/tmp/usb/", 0) == 0 && is_optical_name(last_part(v.path));
}

std::vector<std::string> parse_optical_drives(const std::string &diskstats) {
    std::vector<std::string> drives;
    std::istringstream in(diskstats);
    for (std::string line; std::getline(in, line);) {
        std::istringstream f(line);
        std::string major, minor, name;
        if (f >> major >> minor >> name && is_optical_name(name) &&
            std::find(drives.begin(), drives.end(), name) == drives.end())
            drives.push_back(name);
    }
    std::sort(drives.begin(), drives.end(), platform::natural_less);
    return drives;
}

std::vector<platform::RemovableVolume> media_volumes() {
    std::vector<platform::RemovableVolume> v = platform::removable_volumes();
    if (platform::kIsWebOS) {
        for (auto &x : v) {
            const std::string part = last_part(x.path);
            x.name = is_disc_volume(x) ? tr("CD/DVD drive {name}", {{"name", part}})
                                       : tr("USB drive {name}", {{"name", part}});
        }
    }
    if (const char *extra = std::getenv("VPLAYER_EXTRA_ROOT"); extra != nullptr && extra[0] != '\0') {
        struct stat st {};
        if (stat(extra, &st) == 0 && S_ISDIR(st.st_mode)) {
            platform::RemovableVolume t;
            t.path = extra;
            t.name = "Test folder";
            t.fs_type = "folder";
            v.push_back(std::move(t));
        }
    }
    return v;
}

bool same_volumes(const std::vector<platform::RemovableVolume> &a, const std::vector<platform::RemovableVolume> &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].path != b[i].path) return false;
    return true;
}

namespace {

constexpr const char *kTvMounts = "/proc/1/mounts";  // the TV's mount table (PID 1's root, not the jail's)
constexpr const char *kUsbRoot = "/tmp/usb";

bool read_text(const char *path, std::string *out) {
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream s;
    s << f.rdbuf();
    *out = s.str();
    return true;
}

std::vector<std::string> subfolders(const std::string &dir) {
    std::vector<std::string> names;
    DIR *d = ::opendir(dir.c_str());
    if (d == nullptr) return names;
    while (const dirent *e = ::readdir(d)) {
        const std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        struct stat st {};
        if (::stat((dir + "/" + n).c_str(), &st) == 0 && S_ISDIR(st.st_mode)) names.push_back(n);
    }
    ::closedir(d);
    std::sort(names.begin(), names.end(), platform::natural_less);
    return names;
}

// The last part of "/tmp/usb/sda/sda1": "sda1".
std::string partition_name(const platform::RemovableVolume &v) { return last_part(v.path); }

}  // namespace

std::vector<platform::RemovableVolume> tv_volumes() {
    if (!platform::kIsWebOS) return {};
    std::string text;
    if (read_text(kTvMounts, &text) && !text.empty()) return platform::parse_removable_volumes(text, true);
    // The TV's table is not readable here: the mount points' folders, /tmp/usb/<disk>/<partition>.
    std::vector<platform::RemovableVolume> out;
    for (const auto &disk : subfolders(kUsbRoot)) {
        for (const auto &part : subfolders(std::string(kUsbRoot) + "/" + disk)) {
            platform::RemovableVolume v;
            v.path = std::string(kUsbRoot) + "/" + disk + "/" + part;
            v.name = tr("USB drive {name}", {{"name", part}});
            out.push_back(std::move(v));
        }
    }
    return out;
}

std::vector<std::string> optical_drives() {
    if (!platform::kIsWebOS) return {};
    std::string text;
    return read_text("/proc/diskstats", &text) ? parse_optical_drives(text) : std::vector<std::string>{};
}

std::vector<platform::RemovableVolume> unshared_volumes(const std::vector<platform::RemovableVolume> &tv,
                                                        const std::vector<platform::RemovableVolume> &visible) {
    std::vector<platform::RemovableVolume> out;
    for (const auto &t : tv) {
        const bool shared = std::any_of(visible.begin(), visible.end(),
                                        [&](const platform::RemovableVolume &v) { return v.path == t.path; });
        if (!shared) out.push_back(t);
    }
    return out;
}

std::string tv_mount_line(const std::string &path, bool *readable) {
    std::string table;
    const bool ok = platform::kIsWebOS && read_text(kTvMounts, &table) && !table.empty();
    if (readable != nullptr) *readable = ok;
    if (!ok) return {};
    std::istringstream in(table);
    for (std::string line; std::getline(in, line);) {
        std::istringstream f(line);
        std::string device, point;
        if (f >> device >> point && point == path) return line;
    }
    return {};
}

std::string unshared_title(const std::vector<platform::RemovableVolume> &unshared) {
    if (unshared.empty()) return {};
    if (unshared.size() == 1) return tr("USB drive {name} is connected", {{"name", partition_name(unshared.front())}});
    return trn("{n} USB drive is connected", "{n} USB drives are connected", static_cast<int64_t>(unshared.size()));
}

std::string unshared_names(const std::vector<platform::RemovableVolume> &unshared) {
    std::string names;
    for (const auto &v : unshared) names += (names.empty() ? "" : ", ") + partition_name(v);
    return names;
}

std::string unshared_text(const std::vector<platform::RemovableVolume> &unshared) {
    if (unshared.empty()) return {};
    if (unshared.size() == 1)
        return tr("{title}, but the TV did not share it with apps", {{"title", unshared_title(unshared)}});
    return tr("{title} ({names}), but the TV did not share them with apps",
              {{"title", unshared_title(unshared)}, {"names", unshared_names(unshared)}});
}

std::string unshared_hint(const std::vector<platform::RemovableVolume> &unshared) {
    return unshared.size() == 1 ? tr("A rooted TV can share it: turn on Settings → Share USB drives with root.")
                                : tr("A rooted TV can share them: turn on Settings → Share USB drives with root.");
}

std::vector<platform::FileEntry> recent_videos(const std::vector<platform::RemovableVolume> &volumes, size_t count,
                                               int max_depth, size_t max_entries) {
    std::vector<platform::FileEntry> videos;
    std::deque<std::pair<std::string, int>> queue;
    for (const auto &v : volumes) queue.emplace_back(v.path, 0);
    size_t seen = 0;
    while (!queue.empty() && seen < max_entries) {
        auto [dir, depth] = queue.front();
        queue.pop_front();
        std::vector<platform::FileEntry> entries;
        std::string error;
        if (!platform::list_folder(dir, &entries, &error, max_entries - seen)) continue;
        seen += entries.size();
        for (auto &e : entries) {
            if (e.kind == platform::FileKind::Folder) {
                if (depth + 1 <= max_depth) queue.emplace_back(e.path, depth + 1);
            } else if (e.kind == platform::FileKind::Video) {
                videos.push_back(std::move(e));
            }
        }
    }
    const size_t n = std::min(count, videos.size());
    std::partial_sort(videos.begin(), videos.begin() + static_cast<std::ptrdiff_t>(n), videos.end(),
                      [](const platform::FileEntry &a, const platform::FileEntry &b) {
                          return a.modified_s > b.modified_s;
                      });
    videos.resize(n);
    return videos;
}

std::vector<platform::FileEntry> scan_files(const std::vector<platform::RemovableVolume> &volumes,
                                            const std::vector<platform::FileKind> &kinds, int max_depth,
                                            size_t max_entries) {
    std::vector<platform::FileEntry> out;
    std::deque<std::pair<std::string, int>> queue;
    for (const auto &v : volumes) queue.emplace_back(v.path, 0);
    size_t seen = 0;
    while (!queue.empty() && seen < max_entries) {
        auto [dir, depth] = queue.front();
        queue.pop_front();
        std::vector<platform::FileEntry> entries;
        std::string error;
        if (!platform::list_folder(dir, &entries, &error, max_entries - seen)) continue;
        seen += entries.size();
        for (auto &e : entries) {
            if (e.kind == platform::FileKind::Folder) {
                if (depth + 1 <= max_depth) queue.emplace_back(e.path, depth + 1);
            } else if (std::find(kinds.begin(), kinds.end(), e.kind) != kinds.end()) {
                out.push_back(std::move(e));
            }
        }
    }
    return out;
}

std::string format_bytes(uint64_t bytes) {
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes);
    size_t u = 0;
    while (v >= 1000 && u + 1 < sizeof units / sizeof *units) {
        v /= 1000;
        ++u;
    }
    char buf[32];
    if (u == 0 || v >= 100) {
        std::snprintf(buf, sizeof buf, "%.0f %s", v, units[u]);
    } else {
        std::snprintf(buf, sizeof buf, "%.1f %s", v, units[u]);
    }
    return buf;
}

std::string extension_upper(const std::string &name) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= name.size()) return {};
    std::string ext = name.substr(dot + 1);
    if (ext.size() > 5) return {};
    for (char &c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return ext;
}

bool is_disc(const wnk::platform::FileEntry &e) {
    if (!disc_folder_kind(e.path).empty()) return true;
    const std::string ext = extension_upper(e.name);
    return e.kind == wnk::platform::FileKind::Other && (ext == "ISO" || ext == "IMG");
}

std::string disc_folder_mrl(const std::string &folder, const std::vector<wnk::platform::FileEntry> &entries) {
    for (const auto &e : entries) {
        if (e.kind != wnk::platform::FileKind::Folder) continue;
        std::string n = e.name;
        for (char &c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (n == "VIDEO_TS") return "dvd://" + folder;
        if (n == "BDMV") return "bluray://" + folder;
    }
    return {};
}

std::string disc_folder_kind(const std::string &path) {
    if (path.rfind("dvd://", 0) == 0) return "DVD";
    if (path.rfind("bluray://", 0) == 0) return "BD";
    return {};
}

void sort_files(std::vector<platform::FileEntry> *v, SortMode mode) {
    std::stable_sort(v->begin(), v->end(), [mode](const platform::FileEntry &a, const platform::FileEntry &b) {
        const bool fa = a.kind == platform::FileKind::Folder, fb = b.kind == platform::FileKind::Folder;
        if (fa != fb) return fa;
        if (mode != SortMode::Name && a.modified_s != b.modified_s) {
            if (a.modified_s == 0 || b.modified_s == 0) return b.modified_s == 0;  // undated last
            return mode == SortMode::Newest ? a.modified_s > b.modified_s : a.modified_s < b.modified_s;
        }
        return platform::natural_less(a.name, b.name);
    });
}

bool has_dates(const std::vector<platform::FileEntry> &entries) {
    return std::any_of(entries.begin(), entries.end(), [](const platform::FileEntry &e) { return e.modified_s > 0; });
}

std::string date_text(int64_t seconds, int64_t now_seconds) {
    if (seconds <= 0) return {};
    const std::time_t t = static_cast<std::time_t>(seconds), now = static_cast<std::time_t>(now_seconds);
    std::tm d{}, n{};
    localtime_r(&t, &d);
    localtime_r(&now, &n);
    // Whole days between the two calendar dates (noon to noon, so DST shifts do not matter).
    std::tm dn = d, nn = n;
    dn.tm_hour = nn.tm_hour = 12;
    dn.tm_min = nn.tm_min = dn.tm_sec = nn.tm_sec = 0;
    dn.tm_isdst = nn.tm_isdst = -1;
    const double days = std::difftime(std::mktime(&nn), std::mktime(&dn)) / 86400.0;
    if (days > -0.5 && days < 0.5) return tr("Today");
    if (days >= 0.5 && days < 1.5) return tr("Yesterday");
    static const char *months[] = {N_("Jan"), N_("Feb"), N_("Mar"), N_("Apr"), N_("May"), N_("Jun"),
                                   N_("Jul"), N_("Aug"), N_("Sep"), N_("Oct"), N_("Nov"), N_("Dec")};
    return tr("{day} {month} {year}", {{"day", std::to_string(d.tm_mday)},
                                       {"month", tr(months[d.tm_mon % 12])},
                                       {"year", std::to_string(d.tm_year + 1900)}});
}

std::string display_name(const std::string &name) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) return name;
    // Only an extension goes (1-5 letters and digits): not the rest of a title with a dot in it
    // ("Mr. Robot", "1. Pilot": names other apps and DLNA servers give).
    const size_t ext = name.size() - dot - 1;
    if (ext == 0 || ext > 5) return name;
    for (size_t i = dot + 1; i < name.size(); ++i)
        if (!std::isalnum(static_cast<unsigned char>(name[i]))) return name;
    return name.substr(0, dot);
}

std::string clock_text(int64_t ms) {
    const int64_t s = std::max<int64_t>(0, ms) / 1000;
    char buf[32];
    if (s >= 3600) {
        std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", static_cast<long long>(s / 3600),
                      static_cast<long long>(s / 60 % 60), static_cast<long long>(s % 60));
    } else {
        std::snprintf(buf, sizeof buf, "%lld:%02lld", static_cast<long long>(s / 60), static_cast<long long>(s % 60));
    }
    return buf;
}

int64_t parse_clock(const std::string &text) {
    std::vector<int64_t> parts;
    std::string digits;
    for (const char c : text + " ") {
        if (c >= '0' && c <= '9') {
            digits += c;
            if (digits.size() > 6) return -1;
        } else if (!digits.empty()) {
            parts.push_back(std::stoll(digits));
            digits.clear();
        } else if (c != ' ' && c != ':' && c != '.' && c != '-') {
            return -1;
        }
    }
    if (parts.empty() || parts.size() > 3) return -1;
    int64_t s = 0;
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k > 0 && parts[k] >= 60) return -1;  // minutes and seconds after the first part
        s = s * 60 + parts[k];
    }
    return s * 1000;
}

}  // namespace vplayer
