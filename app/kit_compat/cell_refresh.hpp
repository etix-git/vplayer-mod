// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(cell-refresh): the kit's CollectionView changes its items only through set_items(), which
// drops every cell and has the factory make them again: every visible tile is rebuilt (and its
// pictures loaded again) to change one. for_each_live_cell visits the cells that exist now, so a
// caller can change them in place; cells made later get the change from the factory.
#pragma once

#include "wnk/ui/collection.hpp"

#include <cstddef>

namespace vplayer::compat {

// fn(index, cell) for each live cell of `c`, in index order.
template <typename Fn>
void for_each_live_cell(const wnk::ui::CollectionView &c, Fn &&fn) {
    size_t seen = 0;
    for (size_t i = 0; i < c.count() && seen < c.live_count(); ++i) {
        if (wnk::ui::View *cell = c.cell(i)) {
            ++seen;
            fn(i, *cell);
        }
    }
}

}  // namespace vplayer::compat
