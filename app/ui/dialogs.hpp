// SPDX-License-Identifier: GPL-3.0-or-later
//
// Showing a kit Dialog with its buttons in its panel. The kit puts the buttons added with add_button in
// one row at their natural widths, and a row wider than the panel runs off it (five buttons in Russian
// or German, a list of files). show_dialog breaks them into rows (ui/fit.hpp button_rows) or puts them
// one under another, scrolling past nine, as the kit's Choice lists; the last (Cancel) stays at the
// foot. The moved buttons keep add_button's dismiss-then-run.
#pragma once

#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"

#include <memory>

namespace vplayer::ui {

wnk::ui::Dialog &show_dialog(wnk::ui::Ui &ui, std::unique_ptr<wnk::ui::Dialog> dialog);

}  // namespace vplayer::ui
