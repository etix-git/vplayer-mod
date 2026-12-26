// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(choice-measure): the kit's Choice sizes its value by measuring every option each time it is
// drawn (Choice::value_width): a panel or Settings full of them did that for hundreds of strings a
// frame, which a slow TV feels under a list opened over them. CachedChoice measures them once. Its
// options must not change after it is made (Choice::set_options is not virtual: the width would stay).
#pragma once

#include "wnk/ui/forms.hpp"

namespace vplayer::compat {

class CachedChoice : public wnk::ui::Choice {
 public:
    using wnk::ui::Choice::Choice;

 protected:
    float value_width(wnk::ui::Ui &ui) const override {
        if (width_ < 0) width_ = wnk::ui::Choice::value_width(ui);
        return width_;
    }

 private:
    mutable float width_ = -1;
};

}  // namespace vplayer::compat
