// SPDX-License-Identifier: GPL-3.0-or-later
//
// The pages under the top bar's tabs. Each is a plain View the main screen shows one at a time.
#pragma once

#include "app_settings.hpp"
#include "font_catalog.hpp"
#include "history.hpp"
#include "opensubtitles.hpp"
#include "playlist.hpp"
#include "ui/theme.hpp"
#include "vlc_engine.hpp"

#include "wnk/app/app.hpp"
#include "wnk/async/async.hpp"
#include "wnk/platform/files.hpp"
#include "wnk/ui/collection.hpp"

#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vplayer {

enum class Tab : int { Video = 0, Videos, Music, Browse, Network, Playlists, Count };

// Where a play came from: the app's own screens, or another app's launch ({"play": ...}), after which
// leaving the player quits Pylon (webOS returns to the app that launched it).
enum class PlayOrigin : uint8_t { Ui, Launch };

// What pages need from the app: the shell's services and the main screen's navigation.
struct Services {
    wnk::app::Context *ctx = nullptr;
    // The key/value store: Pylon's own, also under Media Player's ID (default_player.hpp); not ctx->store().
    wnk::storage::KeyValueStore *store = nullptr;
    PlayHistory *history = nullptr;  // resume points, "Continue watching" (main thread)
    const AppSettings *settings = nullptr;
    // The interface's font this start draws with (empty: Pylon Default): subtitles "As the interface"
    // take it (font_catalog.hpp subtitle_font_for).
    FontChoice ui_font_in_use;
    // The font families to offer (font_catalog.hpp): Pylon's and the TV's once found, Pylon's own until
    // then (the TV's are looked for meanwhile). Main thread.
    std::function<std::vector<FontFamily>()> font_families;
    // Where toasts show in this run (toast_place.hpp): the place picked in Settings, from the next start.
    int toast_place = 0;
    // Keeps where the player's control bar reaches up to (PlayerScreen::bar_top) for the toasts'
    // default place from the next start (toast_place.hpp).
    std::function<void(float)> store_bar_top;
    // Changes the settings and stores them (main thread). The change may be kept and run again once
    // the stored settings are read: it must capture by value.
    std::function<void(const std::function<void(AppSettings &)> &)> update_settings;
    // The viewer's own playlists (playlist.hpp), and saving them after a change (main thread).
    std::vector<MyPlaylist> *my_playlists = nullptr;
    std::function<void()> save_my_playlists;
    // Subtitle downloads (opensubtitles.hpp): the viewer's account, a client while one is set up
    // (null otherwise), where downloaded files go, and saving a changed account (secret store).
    vplayer::opensubs::Account subtitles_account;
    std::shared_ptr<vplayer::opensubs::Client> subtitles;
    std::string subtitles_dir;
    std::string tags_file;  // the music tags' cache (music.hpp: TagCache); empty: none kept
    std::function<void(const vplayer::opensubs::Account &)> set_subtitles_account;
    class Thumbnails *thumbnails = nullptr;  // video thumbnails, once libVLC runs (thumbnails.hpp)
    libvlc_instance_t *vlc = nullptr;        // once libVLC runs
    std::chrono::steady_clock::time_point login_cancelled{};  // the viewer last cancelled a sign-in
    std::function<void(Tab)> show_tab;
    std::function<void(const std::string &folder)> browse_to;  // Browse tab, at that folder
    std::function<void(const wnk::platform::FileEntry &)> play;
    // Opens the player on queue[index], with the queue for previous/next (network folders: the
    // entries' paths are libVLC addresses); `shuffle`: queue[index] first, the rest in a random order
    // (the Queue tab turns it off again).
    std::function<void(std::vector<wnk::platform::FileEntry> queue, size_t index, bool shuffle)> play_queue;
    // Opens the picture viewer on queue[index] (image_viewer.hpp); left/right step through the queue.
    std::function<void(std::vector<wnk::platform::FileEntry> queue, size_t index)> view_images;
    std::function<void()> open_stream;  // the Network tab's "Open a network stream" dialog
    // Music in the background (PlayerScreen): the player hands itself over, and says when it stopped.
    std::function<void(wnk::ui::Ui &)> player_to_background;
    // Picture in picture from the player's control bar: the window becomes one (pip.hpp), the player
    // goes into its box (PlayerScreen::start_pip). Unset where the app cannot (no player on top).
    std::function<void(wnk::ui::Ui &)> enter_pip;
    std::function<void(wnk::ui::Ui &)> background_closed;
    // Music plays in the background: files can join its queue, next or at the end.
    std::function<bool()> has_queue;
    std::function<void(wnk::ui::Ui &, const wnk::platform::FileEntry &, bool next)> enqueue;
};

// A screen's remembered view (AppSettings::views), and keeping a change.
inline ViewPrefs view_prefs(const Services &s, const std::string &key) {
    if (s.settings == nullptr) return {};
    const auto it = s.settings->views.find(key);
    return it == s.settings->views.end() ? ViewPrefs{} : it->second;
}
inline void store_view_prefs(Services &s, const std::string &key, bool list, SortMode sort) {
    if (!s.update_settings) return;
    // By value: a change made before the settings are read is kept and applied later.
    s.update_settings([key, list, sort](AppSettings &a) { a.views[key] = ViewPrefs{list, static_cast<int>(sort)}; });
}

// Logs the partitions the TV mounted but did not share with the app (library.hpp unshared_volumes),
// each with the TV's mount line, once per change of the set. Main thread.
void log_unshared(const std::vector<wnk::platform::RemovableVolume> &unshared);

// A file's tile (a video's thumbnail when `thumbs` has one), for Browse, Home and Videos.
ui::TileSpec entry_tile(const wnk::platform::FileEntry &e, class Thumbnails *thumbs = nullptr);
// What the history says of a video on its tile: the Watched chip, or how far it got.
void mark_played(ui::TileSpec *t, const HistoryEntry *h);
// `path`'s history entry, or null.
const HistoryEntry *history_of(const PlayHistory *history, const std::string &path);

class Page : public wnk::ui::View {
 public:
    // The tab became visible.
    virtual void on_shown(wnk::ui::Ui &) {}
    // The settings were read (after the pages were made): the remembered list view and sort.
    virtual void apply_view_prefs(wnk::ui::Ui &) {}
    // Focus into the page: its items where it has some (not the header's controls above them), else
    // its first focusable. `opened` (the tab was just opened, not Right from the rail): with no items
    // the focus stays where it is, on the rail, instead of dropping onto the header's view button; the
    // items take it when they come, if it is still there (take_focus_back).
    void focus_main(wnk::ui::Ui &ui, bool opened = false) {
        waiting_from_ = nullptr;
        if (main_items_ != nullptr && main_items_->visible()) {
            if (main_items_->count() == 0 && opened) {
                waiting_from_ = ui.focused();
                return;
            }
            if (main_items_->count() > 0 &&
                main_items_->focus_index(ui, std::min(main_items_->focused_index(), main_items_->count() - 1)))
                return;
        }
        ui.focus_within(this);
    }
    // Focuses the rail's entry for this page (set by the main screen).
    std::function<void(wnk::ui::Ui &)> to_rail;

 protected:
    // Before the items are emptied (a drive went away): focus in them goes to the rail and waits there,
    // where the kit would drop it onto the header's view button.
    void leave_if_empty(wnk::ui::Ui &ui, size_t count) {
        if (count > 0 || main_items_ == nullptr || !to_rail || !ui.has_focus_within(main_items_)) return;
        to_rail(ui);
        waiting_from_ = ui.focused();
    }
    // Items came: true when the focus waited on the rail for them (focus_main, leave_if_empty) and is
    // still there.
    bool take_focus_back(wnk::ui::Ui &ui) {
        const bool back = waiting_from_ != nullptr && ui.focused() == waiting_from_;
        waiting_from_ = nullptr;
        return back;
    }

    ui::ItemsView *main_items_ = nullptr;  // set by pages with a header above their items

 private:
    const wnk::ui::View *waiting_from_ = nullptr;  // compared, never followed
};

// Home: the last thing watched as a large feature (Resume, Start over), when there is one; the ways
// into media (the drive, network shares, a stream); the newest videos; and the rest of what can be
// continued.
class HomePage : public Page {
 public:
    explicit HomePage(Services &services);
    void update(wnk::ui::Ui &ui, float dt) override;

 private:
    void refresh_volumes(wnk::ui::Ui &ui, bool force);
    void show_recent(wnk::ui::Ui &ui, std::vector<wnk::platform::FileEntry> files);
    void show_continue(wnk::ui::Ui &ui);  // the feature and the "Also in progress" row
    void show_recent_rail();
    void show_resume_picture(const ui::TileSpec &t);  // the feature's picture
    void play_continue(size_t index, bool from_start);
    std::string no_drive_text() const;  // the row's note when no drive can be read

    Services &s_;
    wnk::async::Lifetime lifetime_;
    std::vector<wnk::platform::RemovableVolume> volumes_;
    std::vector<wnk::platform::RemovableVolume> unshared_;  // mounted by the TV, not shared with the app
    std::vector<wnk::platform::FileEntry> recent_;
    std::vector<HistoryEntry> continue_;
    uint64_t history_gen_ = ~uint64_t{0};
    bool recent_loaded_ = false;
    uint64_t thumbs_gen_ = 0;
    float poll_ = 0;
    bool first_ = true;
    // The feature: what to continue, or the drive.
    wnk::ui::Row *resume_ = nullptr;
    wnk::ui::View *resume_pic_ = nullptr;
    wnk::ui::ImageView *resume_img_ = nullptr, *resume_icon_ = nullptr;
    wnk::ui::Label *resume_title_ = nullptr, *resume_detail_ = nullptr;
    wnk::ui::View *resume_bar_ = nullptr, *resume_rest_ = nullptr;
    wnk::ui::View *feature_ = nullptr;
    bool resume_offered_ = false;  // Resume took the focus once
    bool thumbs_seen_ = false;     // the rows were rebuilt once the thumbnailer was there
    ui::SourceCard *usb_ = nullptr;
    wnk::ui::Label *recent_source_ = nullptr;
    wnk::ui::Label *recent_empty_ = nullptr;
    wnk::ui::CollectionView *rail_ = nullptr;
    wnk::ui::View *more_title_ = nullptr, *more_box_ = nullptr;
    wnk::ui::CollectionView *more_ = nullptr;
};

// Browse tab: drives, then folders and files in a grid. Back goes up a folder.
class BrowsePage : public Page {
 public:
    explicit BrowsePage(Services &services);
    // Shows `folder` ("" for the drives), then focuses the entry at `focus_path` if given.
    void open(wnk::ui::Ui &ui, const std::string &folder, const std::string &focus_path = {}, bool take_focus = false);
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void update(wnk::ui::Ui &ui, float dt) override;
    void on_shown(wnk::ui::Ui &ui) override;
    void apply_view_prefs(wnk::ui::Ui &ui) override;

 private:
    void show_items();               // the drives or the entries, as tiles or rows
    void sort_listing();             // entries_ in the chosen order (a disc folder's disc stays first)
    void apply_view(wnk::ui::Ui &ui);  // the view and sort chosen
    void show_volumes(wnk::ui::Ui &ui, const std::string &focus_path = {});
    void show_entries(wnk::ui::Ui &ui, std::vector<wnk::platform::FileEntry> entries, const std::string &error,
                      const std::string &focus_path);
    void place_focus(wnk::ui::Ui &ui, const std::string &focus_path);
    void set_crumbs(const std::string &folder);
    const wnk::platform::RemovableVolume *volume_of(const std::string &path) const;
    void activate(wnk::ui::Ui &ui, size_t index);
    // Holding OK (or the tile's ⋮): a folder's "Play all" and "Shuffle", a file's "Play" and
    // "Shuffle this folder" (and a music file's "Play next" and "Add to the queue" while music plays
    // in the background, a video's "Mark as watched" or "Mark as not watched").
    bool has_menu(size_t index) const;
    void item_menu(wnk::ui::Ui &ui, size_t index);
    void play_files(wnk::ui::Ui &ui, std::vector<wnk::platform::FileEntry> files, size_t index, bool shuffle);

    Services &s_;
    wnk::async::Lifetime lifetime_;
    wnk::async::CancellationSource listing_;
    std::vector<wnk::platform::RemovableVolume> volumes_;
    std::vector<wnk::platform::RemovableVolume> unshared_;  // mounted by the TV, not shared with the app
    std::vector<wnk::platform::FileEntry> entries_;
    std::string folder_;  // empty: the list of drives
    float poll_ = 0;
    bool started_ = false;
    bool want_focus_ = false;  // move focus into the grid when the listing arrives (browse_to)
    uint64_t thumbs_gen_ = 0;
    bool thumbs_seen_ = false;  // the items were rebuilt once the thumbnailer was there
    std::unordered_map<std::string, HistoryEntry> played_;  // the history's entries for this folder's files
    uint64_t played_gen_ = ~uint64_t{0};
    SortMode sorted_ = SortMode::Name;  // the order entries_ is in
    bool view_touched_ = false;         // the viewer changed the view here (the stored one no longer applies)
    wnk::ui::Row *crumbs_ = nullptr;
    wnk::ui::Label *count_ = nullptr;
    wnk::ui::Label *message_ = nullptr;
    ui::ViewControls *view_ctl_ = nullptr;
    ui::ItemsView *items_ = nullptr;
};

// A tab whose feature has not been built yet: says what it will do.
class PlaceholderPage : public Page {
 public:
    PlaceholderPage(const std::string &icon_url, const std::string &title, const std::string &body);
};

}  // namespace vplayer
