// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/fonted_subtitle_view.hpp"

#include "kit_compat/ui_private.hpp"

#include "wnk/log.hpp"

#include <map>
#include <utility>

namespace vplayer {

bool FontedSubtitleView::set_font_file(wnk::ui::Ui &ui, const std::string &path) {
    font_ = wnk::render::kNoFont;
    if (path.empty()) return true;
    static std::map<std::string, wnk::render::FontId> loaded;
    auto it = loaded.find(path);
    if (it == loaded.end()) {
        std::string err;
        const wnk::render::FontId id = ui.renderer().load_font_file(path, &err);
        if (id == wnk::render::kNoFont) WNK_LOGW("player", "subtitles: font %s: %s", path.c_str(), err.c_str());
        it = loaded.emplace(path, id).first;
    }
    font_ = it->second;
    return font_ != wnk::render::kNoFont;
}

void FontedSubtitleView::draw(wnk::ui::Ui &ui) {
    if (font_ == wnk::render::kNoFont) {
        SubtitleView::draw(ui);
        return;
    }
    wnk::ui::Theme &theme = compat::live_theme(ui);
    const wnk::render::FontId bold = std::exchange(theme.bold, font_);
    SubtitleView::draw(ui);
    theme.bold = bold;
}

}  // namespace vplayer
