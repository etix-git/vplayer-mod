// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(focus-speed), KIT-GAP(live-theme): see ui_private.hpp.
#include "kit_compat/ui_private.hpp"

#include "wnk/ui/collection.hpp"
#include "wnk/ui/widgets.hpp"

namespace vplayer::compat {

namespace {

using wnk::ui::CollectionView;
using wnk::ui::ScrollView;
using wnk::ui::Smoothed;
using wnk::ui::Theme;
using wnk::ui::Ui;

// member(Tag{}) is the pointer to the private member the explicit instantiation below names.
template <typename Tag, typename Tag::type Member>
struct Reach {
    friend typename Tag::type member(Tag) { return Member; }
};

#define VPLAYER_REACH(TAG, CLASS, TYPE, NAME)    \
    struct TAG {                                \
        using type = TYPE CLASS::*;             \
        friend type member(TAG);                \
    };                                          \
    template struct Reach<TAG, &CLASS::NAME>;

VPLAYER_REACH(UiTheme, Ui, Theme, theme_)
VPLAYER_REACH(UiRingX, Ui, Smoothed, ring_dx_)
VPLAYER_REACH(UiRingY, Ui, Smoothed, ring_dy_)
VPLAYER_REACH(UiRingW, Ui, Smoothed, ring_dw_)
VPLAYER_REACH(UiRingH, Ui, Smoothed, ring_dh_)
VPLAYER_REACH(ScrollSpring, ScrollView, Smoothed, scroll_)
VPLAYER_REACH(CollectionSpring, CollectionView, Smoothed, scroll_)

#undef VPLAYER_REACH

}  // namespace

void quicken_focus_ring(Ui &ui) {
    for (Smoothed Ui::*m : {member(UiRingX{}), member(UiRingY{}), member(UiRingW{}), member(UiRingH{})})
        (ui.*m).rate = kQuickRingRate;
}

void quicken_scrolling(wnk::ui::View &root) {
    if (auto *s = dynamic_cast<ScrollView *>(&root)) {
        (s->*member(ScrollSpring{})).rate = kQuickScrollRate;
    } else if (auto *c = dynamic_cast<CollectionView *>(&root)) {
        (c->*member(CollectionSpring{})).rate = kQuickScrollRate;
    }
    for (const auto &child : root.children()) quicken_scrolling(*child);
}

Theme &live_theme(Ui &ui) { return ui.*member(UiTheme{}); }

float focus_ring_rate(const Ui &ui) { return (ui.*member(UiRingX{})).rate; }

}  // namespace vplayer::compat
