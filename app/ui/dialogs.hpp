// SPDX-License-Identifier: GPL-3.0-or-later
//
// Showing a kit Dialog, its buttons fitted to its panel first (KIT-GAP(dialog-buttons),
// kit_compat/dialog_buttons.hpp): use it instead of Ui::show_dialog.
#pragma once

#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"

#include <memory>

namespace vplayer::ui {

wnk::ui::Dialog &show_dialog(wnk::ui::Ui &ui, std::unique_ptr<wnk::ui::Dialog> dialog);

}  // namespace vplayer::ui
