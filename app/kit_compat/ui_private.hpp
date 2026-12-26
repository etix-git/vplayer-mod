// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(focus-speed): the kit moves the focus ring and scrolls its lists with springs of a fixed rate
// (the ring 22 a second, about 0.2 s to arrive; the lists 16, about 0.3 s), private to Ui, ScrollView
// and CollectionView. On a slow TV the focus so trails behind the remote. quicken_* make them twice as
// quick.
// KIT-GAP(live-theme): the kit takes its Theme once, in Ui's constructor, and has no setter. live_theme
// is the Ui's own copy, so the focus colour can change while the app runs (Settings → Focus colour).
//
// Both reach private members through an explicit instantiation (the names in one are not checked for
// access): the kit is not changed. A kit that renames them fails to build here, not at run time.
#pragma once

#include "wnk/ui/ui.hpp"

namespace vplayer::compat {

inline constexpr float kQuickRingRate = 44;    // about 0.1 s to arrive; the kit's 22
inline constexpr float kQuickScrollRate = 32;  // about 0.15 s; the kit's 16

// The focus ring's move from one view to the next (the Ui keeps the springs: once is enough).
void quicken_focus_ring(wnk::ui::Ui &ui, float rate = kQuickRingRate);
// Every ScrollView and CollectionView in the tree under `root` (each has its own spring: call again
// for views made later).
void quicken_scrolling(wnk::ui::View &root, float rate = kQuickScrollRate);
// The theme the Ui draws with. Views read it as they draw; a few take colours when they are made.
wnk::ui::Theme &live_theme(wnk::ui::Ui &ui);
// The ring's spring rate now (for the tests).
float focus_ring_rate(const wnk::ui::Ui &ui);

}  // namespace vplayer::compat
