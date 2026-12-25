// SPDX-License-Identifier: GPL-3.0-or-later
//
// Music tab: the albums on the drives (music.hpp: a folder of audio files, its artwork when the
// folder has a cover image), "Shuffle all", "Songs", "Artists" and "Genres" first; an album shows its
// tracks, and a track plays with the rest of the album after it; Songs lists every track by name, a
// genre its tracks, and one plays with the rest of the list after it. Back returns to the albums.
// Drives are scanned on a worker when the tab is shown and when drives come or go; then the tracks'
// tags, a few at a time on a worker, those not in the tag cache (music.hpp) only.
#pragma once

#include "music.hpp"
#include "pages.hpp"

#include <memory>
#include <mutex>
#include <vector>

namespace vplayer {

class MusicPage : public Page {
 public:
    explicit MusicPage(Services &services);
    ~MusicPage() override;
    void on_shown(wnk::ui::Ui &ui) override;
    void update(wnk::ui::Ui &ui, float dt) override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void apply_view_prefs(wnk::ui::Ui &ui) override;

 private:
    void scan();
    void sort_albums();              // listed_ in the chosen order
    void apply_view(wnk::ui::Ui &ui);
    // The albums: all of them (artist < 0) or one artist's.
    void show_albums(wnk::ui::Ui &ui, size_t focus, int artist = -1);
    void show_artists(wnk::ui::Ui &ui, size_t focus);
    void add_crumb(wnk::ui::Ui &ui, const std::string &text, bool current);
    void show_album(wnk::ui::Ui &ui, size_t album);
    void show_tracks(wnk::ui::Ui &ui);
    void show_songs(wnk::ui::Ui &ui, size_t focus);
    void show_genres(wnk::ui::Ui &ui, size_t focus);
    void show_genre(wnk::ui::Ui &ui, size_t genre, size_t focus);
    // Tags: the cache file once, then the tracks not in it, a chunk per worker task.
    void read_tags_start();
    void read_tags_next();
    void tags_done();
    std::string albums_count() const;
    void activate(wnk::ui::Ui &ui, size_t i);
    std::string empty_text() const;  // the note when no album shows

    Services &s_;
    wnk::async::Lifetime lifetime_;
    std::vector<wnk::platform::RemovableVolume> volumes_;
    std::vector<wnk::platform::RemovableVolume> unshared_;  // mounted by the TV, not shared with the app
    std::vector<Album> albums_;
    bool scanned_ = false, scanning_ = false;
    enum class Level : uint8_t { Albums, Artists, Album, Songs, Genres, Genre };
    Level view_ = Level::Albums;
    int album_ = -1;   // the album shown, -1: none
    int artist_ = -1;  // the artist whose albums show (or whose album), -1: all albums
    std::vector<Artist> artists_;
    std::vector<size_t> listed_;  // the album indexes the albums grid shows, after its first tiles
    size_t lead_ = 0;             // tiles before the albums (leads_.size())
    enum class Lead : uint8_t { Shuffle, PlayAll, Songs, Artists, Genres };
    std::vector<Lead> leads_;
    size_t lead_index(Lead l) const;
    std::vector<TrackTags> tags_;   // of the album shown, once read
    std::vector<size_t> order_;     // its tracks in tag order
    // Songs: every track, by name (album index, track index).
    std::vector<std::pair<size_t, size_t>> songs_;
    // Tags of every track (the cache), and the genres in them.
    TagCache cache_;
    bool cache_loaded_ = false;
    bool tagging_ = false;         // reading (cache or tracks)
    bool tags_need_vlc_ = false;   // tracks left unread because libVLC did not run yet
    bool cache_dirty_ = false;
    uint64_t tag_gen_ = 0;         // a new pass (drives changed) drops the old one's results
    std::vector<wnk::platform::FileEntry> tag_todo_;
    size_t tag_next_ = 0, tag_saved_at_ = 0;
    wnk::async::CancellationSource tag_cancel_;
    std::vector<Genre> genres_;
    int genre_ = -1;  // the genre shown
    std::vector<std::pair<size_t, size_t>> genre_tracks_;  // its tracks, as shown
    void save_cache();  // on a worker; the newest save wins
    struct SaveState {
        std::mutex mu;
        uint64_t written = 0;
    };
    std::shared_ptr<SaveState> save_state_ = std::make_shared<SaveState>();
    uint64_t save_seq_ = 0;
    std::vector<Lead> leads_for(int artist) const;
    float poll_ = 0;
    SortMode sorted_ = SortMode::Name;  // the order listed_ is in
    bool view_touched_ = false;
    wnk::ui::Row *crumbs_ = nullptr;
    wnk::ui::Label *count_ = nullptr;
    wnk::ui::Label *message_ = nullptr;
    ui::ViewControls *view_ctl_ = nullptr;
    ui::ItemsView *items_ = nullptr;
};

}  // namespace vplayer
