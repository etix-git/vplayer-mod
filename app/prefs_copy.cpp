// SPDX-License-Identifier: GPL-3.0-or-later
#include "prefs_copy.hpp"

#include <cstdio>
#include <fstream>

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

}  // namespace vplayer
