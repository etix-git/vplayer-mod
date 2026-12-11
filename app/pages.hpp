// SPDX-License-Identifier: GPL-3.0-or-later
//
// The pages under the top bar's tabs. Each is a plain View the main screen shows one at a time.
#pragma once

#include "app_settings.hpp"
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
#include <vector>

namespace vplayer {

enum class Tab : int { Video = 0, Music, Browse, Network, Playlists, Count };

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
    std::function<void(const vplayer::opensubs::Account &)> set_subtitles_account;
    class Thumbnails *thumbnails = nullptr;  // video thumbnails, once libVLC runs (thumbnails.hpp)
    libvlc_instance_t *vlc = nullptr;        // once libVLC runs
    std::chrono::steady_clock::time_point login_cancelled{};  // the viewer last cancelled a sign-in
    std::function<void(Tab)> show_tab;
    std::function<void(const std::string &folder)> browse_to;  // Browse tab, at that folder
    std::function<void(const wnk::platform::FileEntry &)> play;
    // Opens the player on queue[index], with the queue for previous/next (network folders: the
    // entries' paths are libVLC addresses).
    std::function<void(std::vector<wnk::platform::FileEntry> queue, size_t index)> play_queue;
    // Opens the picture viewer on queue[index] (image_viewer.hpp); left/right step through the queue.
    std::function<void(std::vector<wnk::platform::FileEntry> queue, size_t index)> view_images;
    std::function<void()> open_stream;  // the Network tab's "Open a network stream" dialog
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

class Page : public wnk::ui::View {
 public:
    // The tab became visible.
    virtual void on_shown(wnk::ui::Ui &) {}
    // The settings were read (after the pages were made): the remembered list view and sort.
    virtual void apply_view_prefs(wnk::ui::Ui &) {}
};

// Video tab: the USB drive (or how to add media) as a hero card, shortcuts, and the newest videos.
class HomePage : public Page {
 public:
    explicit HomePage(Services &services);
    void update(wnk::ui::Ui &ui, float dt) override;

 private:
    void refresh_volumes(wnk::ui::Ui &ui, bool force);
    void show_recent(wnk::ui::Ui &ui, std::vector<wnk::platform::FileEntry> files);
    void show_rail(wnk::ui::Ui &ui);  // the selected list: continue watching, or recently added
    std::string rail_thumbnail(size_t i);  // the thumbnail of the rail's item i, if there is one yet
    std::string no_drive_text() const;  // the rail's note when no drive can be read

    Services &s_;
    wnk::async::Lifetime lifetime_;
    std::vector<wnk::platform::RemovableVolume> volumes_;
    std::vector<wnk::platform::RemovableVolume> unshared_;  // mounted by the TV, not shared with the app
    std::vector<wnk::platform::FileEntry> recent_;
    std::vector<HistoryEntry> continue_;
    uint64_t history_gen_ = ~uint64_t{0};
    int rail_mode_ = 1;           // 0 continue watching, 1 recently added
    bool continue_shown_ = false;  // switched to "Continue watching" once it had entries
    bool recent_loaded_ = false;
    uint64_t thumbs_gen_ = 0;
    float poll_ = 0;
    bool first_ = true;
    ui::PillTabs *rail_tabs_ = nullptr;
    ui::HeroCard *hero_ = nullptr;
    wnk::ui::Label *recent_source_ = nullptr;
    wnk::ui::Label *recent_empty_ = nullptr;
    wnk::ui::CollectionView *rail_ = nullptr;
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
