// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings as a full screen: the sections down the left (the one you are in marked with the accent),
// their rows on a panel to the right, in one list that scrolls with the focus. Picking a section (OK or
// Right) moves into its rows; Back from the rows returns to the sections, Back there closes the screen.
// The rows are the kit's (Choice, Toggle, Slider, ValueRow), added by whoever builds the screen.
#pragma once

#include "clock_look.hpp"

#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"
#include "wnk/ui/widgets.hpp"

#include <functional>
#include <string>
#include <vector>

namespace vplayer::ui {

class ScreenClock;

class SettingsScreen : public wnk::ui::Screen {
 public:
    SettingsScreen();

    // Where rows go: after the last section() heading.
    wnk::ui::Column &body();
    // Starts a section: its heading in the list and its entry on the left.
    void section(const std::string &title);
    // An entry at the bottom of the left column that runs `on_pick` on OK (About Pylon); Right does nothing.
    void add_link(const std::string &title, std::function<void(wnk::ui::Ui &)> on_pick);
    // The main screen's clock (Settings → Clock), shown here too: the screen covers the main one.
    void set_clock(const UiClock &look);

    void on_show(wnk::ui::Ui &ui) override;
    bool on_back(wnk::ui::Ui &ui) override;

 private:
    class SectionButton;
    class Body;
    struct Section {
        SectionButton *button = nullptr;
        wnk::ui::View *heading = nullptr;
    };
    void set_current(int index);
    int section_of(const wnk::ui::View *row) const;  // the section a row of the body is in
    void enter(wnk::ui::Ui &ui, int index);         // focus the section's first row
    void scroll_to_section(int index);

    wnk::ui::Column *nav_ = nullptr;
    wnk::ui::Column *list_ = nullptr;  // the sections' entries
    wnk::ui::ScrollView *scroll_ = nullptr;
    Body *body_ = nullptr;
    ScreenClock *clock_ = nullptr;  // made by the first set_clock
    std::vector<Section> sections_;
    int current_ = -1;
    bool first_show_ = true;
    size_t links_ = 0;  // the links at the bottom of the left column
};

}  // namespace vplayer::ui
