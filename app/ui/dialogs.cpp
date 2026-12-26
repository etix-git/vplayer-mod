// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs.hpp"

#include "kit_compat/dialog_buttons.hpp"

namespace vplayer::ui {

wnk::ui::Dialog &show_dialog(wnk::ui::Ui &ui, std::unique_ptr<wnk::ui::Dialog> dialog) {
    compat::fit_dialog_buttons(ui, *dialog);  // KIT-GAP(dialog-buttons)
    return ui.show_dialog(std::move(dialog));
}

}  // namespace vplayer::ui
