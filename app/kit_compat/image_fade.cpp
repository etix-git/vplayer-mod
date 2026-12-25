// SPDX-License-Identifier: GPL-3.0-or-later
#include "kit_compat/image_fade.hpp"

#include <algorithm>
#include <utility>

namespace vplayer::compat {

FadeInImage::FadeInImage(std::string url, float fade_s) : ImageView(std::move(url)), fade_s_(fade_s) { apply(); }

void FadeInImage::apply() {
    // At opacity 0 the kit skips drawing this view but still updates it (update_tree looks only at
    // visibility), so the load goes on.
    set_opacity(shown_);
    if (under_ != nullptr) under_->set_opacity(shown_ >= 1 ? 0 : 1);
}

void FadeInImage::update(wnk::ui::Ui &ui, float dt) {
    ImageView::update(ui, dt);
    if (state() != State::Ready) {
        shown_ = 0;
    } else if (shown_ < 1) {
        shown_ = fade_s_ > 0 ? std::min(1.0f, shown_ + dt / fade_s_) : 1.0f;
    }
    apply();
}

void FadeInImage::draw(wnk::ui::Ui &ui) {
    // No placeholder. (ImageView::draw still draws one for the single frame in which it finds the
    // pixels evicted from memory; update() then hides the view until they are loaded again.)
    if (state() == State::Ready) ImageView::draw(ui);
}

}  // namespace vplayer::compat
