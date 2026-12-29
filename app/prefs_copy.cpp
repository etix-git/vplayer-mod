// SPDX-License-Identifier: GPL-3.0-or-later
#include "prefs_copy.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace vplayer {

std::string read_prefs_line(const std::string &dir, const char *name) {
    if (dir.empty()) return {};
    std::ifstream f(dir + "/" + name);
    std::string line;
    if (!f || !std::getline(f, line)) return {};
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
    return line;
}

bool write_prefs_line(const std::string &dir, const char *name, const std::string &line) {
    if (dir.empty()) return false;
    const std::string path = dir + "/" + name, tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << line << '\n';
        if (!f.flush()) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

size_t empty_folder(const std::string &dir) {
    namespace fs = std::filesystem;
    const fs::path p(dir);
    if (dir.empty() || !p.is_absolute() || p.lexically_normal() == p.root_path() || p.filename().empty()) return 0;
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(p, ec))) return 0;  // a link to a folder is not emptied
    size_t removed = 0;
    for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code rm;
        if (fs::remove_all(it->path(), rm) > 0 && !rm) ++removed;  // remove_all takes a link, not its target
    }
    return removed;
}

}  // namespace vplayer
