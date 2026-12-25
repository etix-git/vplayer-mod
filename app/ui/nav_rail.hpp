// SPDX-License-Identifier: GPL-3.0-or-later
//
// The navigation rail down the left of the main screen: the app's mark, then Search and the sections
// (Home, Music, Browse, Network, Playlists), and Settings at the bottom. The current section has a dark
// fill, an accent bar on its edge and an accent icon; the focused item is solid white with dark text,
// so only one thing ever looks focused. Up and Down move along it, OK picks, Right leaves it.
// Music playing in the background shows above Settings (set_now_playing): its title and album, or
// "Paused"; OK on it opens the player again.
#pragma once

#include "wnk/ui/ui.hpp"
#include "wnk/ui/widgets.hpp"

#include <functional>
#include <string>
#include <vector>

namespace vplayer::ui {

class NavRail : public wnk::ui::Column {
 public:
    struct Item {
        std::string icon;   // "home": nav-home.svg, nav-home-dark.svg, nav-home-accent.svg
        std::string label;
        std::string name;   // the view's name ("nav.home")
    };
    using Handler = std::function<void(wnk::ui::Ui &, int)>;

    // `items` from the top, then `bottom` (Settings) pinned to the bottom; `on_pick` gets the item's
    // index (bottom: items.size()). `on_right`: Right on an item (focus into the page).
    NavRail(std::vector<Item> items, Item bottom, Handler on_pick, std::function<void(wnk::ui::Ui &)> on_right);

    // The section shown (-1 for none).
    void set_current(int index);
    int current() const { return current_; }
    wnk::ui::View &item(int index);
    int count() const { return static_cast<int>(items_.size()); }

    // The music playing in the background, or nothing (`title` empty). OK on it runs `on_open`.
    void set_now_playing(const std::string &title, const std::string &detail, bool paused);
    std::function<void(wnk::ui::Ui &)> on_open_now_playing;
    wnk::ui::View *now_playing() const;

    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;

 private:
    class NavItem;
    class NowPlaying;
    std::vector<NavItem *> items_;
    NowPlaying *now_ = nullptr;
    std::vector<wnk::ui::View *> order() const;  // the focusable items, top to bottom
    int current_ = -1;
    std::function<void(wnk::ui::Ui &)> on_right_;
};

}  // namespace vplayer::ui
