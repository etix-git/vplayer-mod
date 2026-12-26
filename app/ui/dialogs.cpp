// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs.hpp"

#include "ui/fit.hpp"

#include "wnk/ui/widgets.hpp"

#include <vector>

namespace vplayer::ui {

using namespace wnk::ui;

namespace {

constexpr float kGap = 24;      // the kit's button row
constexpr size_t kListRows = 9;  // past this, the list scrolls (as Choice::open_list)

void fit_buttons(Ui &ui, Dialog &d) {
    View *body = &d.body();
    View *panel = body->parent();
    if (panel == nullptr || panel->width().kind != Dim::Fixed) return;
    // The kit's button row: the panel's child after the body, holding the buttons.
    View *row = nullptr;
    for (const auto &c : panel->children())
        if (c.get() != body && !c->children().empty() && dynamic_cast<Button *>(c->children().front().get()) != nullptr)
            row = c.get();
    if (row == nullptr || row->children().size() < 2) return;
    std::vector<View *> buttons;
    std::vector<float> widths;
    for (const auto &c : row->children()) {
        buttons.push_back(c.get());
        widths.push_back(c->measure(ui, {1e6f, 1e6f}).w);
    }
    const float room = panel->width().value - panel->padding().left - panel->padding().right;
    const std::vector<size_t> rows = button_rows(widths, kGap, room);
    if (rows.size() == 1) return;
    if (rows.empty()) {  // one under another, full width
        const size_t n = buttons.size() - 1;
        View *list = nullptr;
        if (n > kListRows) {
            auto &scroll = d.body().add<ScrollView>();
            scroll.set_width(Dim::fill());
            scroll.set_height(Dim::fixed(640));
            list = &scroll.add<Column>(16);
        } else {
            list = &d.body().add<Column>(16);
        }
        list->set_width(Dim::fill());
        for (size_t i = 0; i < n; ++i) {
            auto b = row->take_child(buttons[i]);
            b->set_width(Dim::fill());
            list->add_child(std::move(b));
        }
        return;
    }
    // Rows of buttons, each centred in the dialog (the kit's one row starts at the left).
    size_t at = 0;
    for (size_t r = 0; r + 1 < rows.size(); ++r) {  // the last row stays where the kit put it
        auto &line = d.body().add<Row>(kGap);
        line.set_justify(Align::Center);
        for (size_t i = 0; i < rows[r]; ++i) line.add_child(row->take_child(buttons[at++]));
    }
    if (auto *last = dynamic_cast<Box *>(row)) last->set_justify(Align::Center);
}

}  // namespace

Dialog &show_dialog(Ui &ui, std::unique_ptr<Dialog> dialog) {
    fit_buttons(ui, *dialog);
    return ui.show_dialog(std::move(dialog));
}

}  // namespace vplayer::ui
