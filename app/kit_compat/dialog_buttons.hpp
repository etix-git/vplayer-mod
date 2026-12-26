// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(dialog-buttons): the kit's Dialog puts the buttons added with add_button in one row at their
// natural widths, and a row wider than the panel runs off it (five buttons in Russian or German, a list
// of files). fit_dialog_buttons breaks them into rows (ui/fit.hpp button_rows), each centred, or puts
// them one under another, scrolling past nine, as the kit's Choice lists; the last (Cancel) stays at
// the foot. The moved buttons keep add_button's dismiss-then-run. It relies on how the kit builds a
// Dialog: in its panel, the body, then the row of buttons.
#pragma once

#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"

namespace vplayer::compat {

// Before the dialog is shown. Leaves it as it is when the buttons fit in one row, or when its panel
// has no fixed width (set_panel_width).
void fit_dialog_buttons(wnk::ui::Ui &ui, wnk::ui::Dialog &dialog);

}  // namespace vplayer::compat
