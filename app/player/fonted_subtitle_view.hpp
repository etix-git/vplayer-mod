// SPDX-License-Identifier: GPL-3.0-or-later
//
// The kit's SubtitleView in the subtitles' own font (Settings → Subtitles → Subtitle font): it draws plain
// text in the theme's bold, so that bold is swapped for the subtitle font while it draws, through the
// Ui's own theme (kit_compat/ui_private.hpp, KIT-GAP(live-theme)). The kit is not changed.
#pragma once

#include "wnk/media/subtitle_view.hpp"
#include "wnk/render/renderer.hpp"

#include <string>

namespace vplayer {

class FontedSubtitleView : public wnk::media::SubtitleView {
 public:
    // The font file for the text; empty: the theme's bold. Loaded once per file (the kit keeps a font for
    // the app's life). False when it cannot be loaded: the theme's bold stays.
    bool set_font_file(wnk::ui::Ui &ui, const std::string &path);

 protected:
    void draw(wnk::ui::Ui &ui) override;

 private:
    wnk::render::FontId font_ = wnk::render::kNoFont;
};

}  // namespace vplayer
