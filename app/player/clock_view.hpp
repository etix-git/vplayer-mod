// SPDX-License-Identifier: GPL-3.0-or-later
//
// The clock over the playing video (PlayerScreen): the time of day in a corner of the view (the
// whole screen), in the viewer's look (ClockLook, the panel's Player tab). libass draws the text and
// its outline, as it draws text subtitles on the TV's decoder (an even outline, also when
// see-through); without libass, the kit's text with an outline of offset copies. A new minute
// changes what is drawn, so the shell presents one frame for it: nothing else ticks.
#pragma once

#include "clock_look.hpp"

#include "wnk/media/ass_renderer.hpp"
#include "wnk/render/renderer.hpp"
#include "wnk/ui/view.hpp"

#include <memory>
#include <string>
#include <vector>

namespace vplayer {

class ClockView : public wnk::ui::View {
 public:
    // `font_file`: the font libass draws with (the subtitles' Inter SemiBold).
    explicit ClockView(std::string font_file);
    ~ClockView() override;

    void set_look(const ClockLook &look);
    const std::string &text() const { return text_; }  // as shown now; tests and the log

    void update(wnk::ui::Ui &ui, float dt) override;
    void draw(wnk::ui::Ui &ui) override;

 private:
    void make_textures(wnk::render::Renderer &r);  // the text through libass, for text_ and look_
    void release_textures();

    std::string font_file_;
    ClockLook look_;
    std::string text_;
    int minute_ = -1;     // the minute of the year text_ was made for; -1: make it again
    bool dirty_ = true;   // text_ or look_ changed since the textures were made
    std::unique_ptr<wnk::media::AssRenderer> ass_;
    bool ass_tried_ = false;
    // libass's drawing: textures placed from the ink's top-left corner, and the ink's size.
    struct Piece {
        wnk::render::TextureId id = wnk::render::kNoTexture;
        wnk::Rect at;
    };
    std::vector<Piece> pieces_;
    float ink_w_ = 0, ink_h_ = 0;
    wnk::render::Renderer *renderer_ = nullptr;  // the textures' owner (set by draw)
};

}  // namespace vplayer
