// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings → Appearance → Font: the families Pylon has (its fonts/ folder) and the TV's own, each name
// drawn in its own font, the one in use marked. OK picks one; it shows from the next start (the kit
// loads its fonts once). A spinner until the families are found (font_catalog.hpp, on a worker).
#pragma once

#include "font_catalog.hpp"

#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"
#include "wnk/ui/widgets.hpp"

#include <functional>
#include <string>
#include <vector>

namespace vplayer::ui {

class FontScreen : public wnk::ui::Screen {
 public:
    using Pick = std::function<void(wnk::ui::Ui &, const FontFamily &)>;
    // `current`: the regular file of the family chosen (absolute; Pylon Default's when none is); `fonts_dir`:
    // where a user puts fonts, shown as a hint.
    FontScreen(std::string current, const std::string &fonts_dir, Pick on_pick);
    // The families found: their rows, the one in use focused.
    void set_families(wnk::ui::Ui &ui, std::vector<FontFamily> families);

 private:
    class Row;
    void pick(wnk::ui::Ui &ui, const FontFamily &f);

    std::string current_;
    Pick on_pick_;
    wnk::ui::Column *list_ = nullptr;
    wnk::ui::View *spinner_ = nullptr;
    std::vector<Row *> rows_;
};

}  // namespace vplayer::ui
