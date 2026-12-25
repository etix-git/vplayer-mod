// SPDX-License-Identifier: GPL-3.0-or-later
//
// Videos tab: every video on the drives (video_library.hpp), a series' episodes as one show. A video
// plays with the rest of its folder (as in Browse); a show opens its episodes, first "Continue" with
// the next one not watched, and an episode plays with the rest of the show after it. Tiles carry the
// history's watched marks and progress; holding OK on a video or an episode marks it watched or
// not, on a show all its episodes. Drives are scanned on a worker when the tab is first shown and
// when drives come or go.
#pragma once

#include "pages.hpp"
#include "video_library.hpp"

#include <vector>

namespace vplayer {

class VideosPage : public Page {
 public:
    explicit VideosPage(Services &services);
    void on_shown(wnk::ui::Ui &ui) override;
    void update(wnk::ui::Ui &ui, float dt) override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void apply_view_prefs(wnk::ui::Ui &ui) override;

 private:
    void scan();
    void sort_items();
    void apply_view(wnk::ui::Ui &ui);
    void show_all(wnk::ui::Ui &ui, size_t focus);
    void show_show(wnk::ui::Ui &ui, size_t item, size_t focus);
    void refresh(wnk::ui::Ui &ui);  // the same view again (marks changed), focus kept
    void activate(wnk::ui::Ui &ui, size_t i);
    bool has_menu(size_t i) const;
    void item_menu(wnk::ui::Ui &ui, size_t i);
    size_t next_episode(const VideoItem &show) const;  // the first one not watched (0 when all are)
    const wnk::platform::FileEntry *tile_file(size_t i) const;  // the file whose picture tile i shows
    std::string empty_text() const;

    Services &s_;
    wnk::async::Lifetime lifetime_;
    std::vector<wnk::platform::RemovableVolume> volumes_;
    std::vector<wnk::platform::RemovableVolume> unshared_;
    std::vector<VideoItem> items_all_;
    std::vector<size_t> listed_;  // items_all_ in the chosen order
    bool scanned_ = false, scanning_ = false;
    int show_ = -1;               // the show whose episodes show, -1: all videos
    float poll_ = 0;
    uint64_t history_gen_ = ~uint64_t{0};
    uint64_t thumbs_gen_ = 0;
    SortMode sorted_ = SortMode::Name;
    bool view_touched_ = false;
    wnk::ui::Row *crumbs_ = nullptr;
    wnk::ui::Label *count_ = nullptr;
    wnk::ui::Label *message_ = nullptr;
    ui::ViewControls *view_ctl_ = nullptr;
    ui::ItemsView *items_ = nullptr;
};

}  // namespace vplayer
