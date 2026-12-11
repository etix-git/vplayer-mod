// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(image-fade): the kit's ImageView draws a pulsing grey placeholder until its picture arrives,
// and a picture arrives one frame later at the soonest, even from the memory cache (ImageSource::load
// calls back "never inside this call"). A tile made again for any reason (a new thumbnail, a scroll)
// so blinks grey. FadeInImage draws nothing until the picture is there, then fades it in over what is
// under it (the tile's icon), which it then hides. A picture that fails leaves that view showing.
#pragma once

#include "wnk/ui/widgets.hpp"

#include <string>

namespace vplayer::compat {

class FadeInImage : public wnk::ui::ImageView {
 public:
    explicit FadeInImage(std::string url = {}, float fade_s = 0.15f);
    // The view this picture covers once shown: made transparent while the picture is fully in, shown
    // again while it is not (loading another URL, reloading evicted pixels). Not owned; a sibling that
    // outlives this view (the same tile). nullptr: none.
    void set_covers(wnk::ui::View *under) { under_ = under; }
    float shown() const { return shown_; }  // 0..1, the opacity now

 protected:
    void update(wnk::ui::Ui &ui, float dt) override;
    void draw(wnk::ui::Ui &ui) override;

 private:
    void apply();
    float fade_s_;
    float shown_ = 0;
    wnk::ui::View *under_ = nullptr;
};

}  // namespace vplayer::compat
