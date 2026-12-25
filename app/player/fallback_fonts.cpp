// SPDX-License-Identifier: GPL-3.0-or-later
#include "fallback_fonts.hpp"

#include <fstream>
#include <iterator>
#include <map>

namespace vplayer {

std::vector<wnk::media::FontAttachment> fallback_fonts(const std::string &font_dir) {
    static std::map<std::string, std::vector<wnk::media::FontAttachment>> read;  // they are some MB
    std::vector<wnk::media::FontAttachment> &out = read[font_dir];
    if (!out.empty()) return out;
    for (const char *script : {"Latin", "Arabic", "Hebrew", "Thai", "Devanagari", "Bengali", "Gurmukhi", "Gujarati", "Oriya",
                               "Tamil", "Telugu", "Kannada", "Malayalam", "Armenian", "Sinhala", "Georgian",
                               "Lao", "Khmer", "Myanmar", "Ethiopic", "Thaana", "Tibetan", "CJK", "Korean"}) {
        const std::string name = std::string("Fallback-") + script + ".ttf";
        std::ifstream in(font_dir + "/" + name, std::ios::binary);
        std::vector<uint8_t> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (!data.empty()) out.push_back({name, std::make_shared<const std::vector<uint8_t>>(std::move(data))});
    }
    return out;
}

}  // namespace vplayer
