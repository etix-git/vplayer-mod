// SPDX-License-Identifier: GPL-3.0-or-later
#include "music_page.hpp"

#include "library.hpp"
#include "tr.hpp"
#include "vlc_engine.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <ctime>
#include <random>

namespace vplayer {

using namespace wnk::ui;
using wnk::Size;
namespace input = wnk::input;
namespace platform = wnk::platform;
using vplayer::ui::Chip;
using vplayer::ui::Tile;
using vplayer::ui::TileSpec;
namespace col = vplayer::ui::col;
namespace metric = vplayer::ui::metric;

namespace {
constexpr const char *kCat = "music";
constexpr float kPollSeconds = 2;
constexpr size_t kTagChunk = 24;        // tracks per worker task
constexpr size_t kTagSaveEvery = 240;   // tracks read between saves of the cache
std::string file_url(const std::string &path) { return path.empty() ? std::string() : "file://" + path; }
}  // namespace

MusicPage::MusicPage(Services &services) : s_(services) {
    name = "page.music";
    auto &col = add<Column>(24);
    // The folder's name as the page's title (with the way there before it), then its count and the
    // view controls on a row of their own.
    const ui::PageHeader page_header = ui::add_page_header(col);
    crumbs_ = page_header.crumbs;
    count_ = page_header.count;
    auto &header = *page_header.tools;
    view_ctl_ = &header.add<ui::ViewControls>("music", [this](Ui &u, bool, SortMode) {
        view_touched_ = true;
        store_view_prefs(s_, "music", view_ctl_->list(), view_ctl_->sort());
        apply_view(u);
    });
    const ViewPrefs prefs = view_prefs(s_, "music");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));

    auto &body = col.add<View>();
    body.set_height(Dim::fill());
    items_ = &body.add<ui::ItemsView>("music");
    main_items_ = items_;
    items_->on_activate = [this](Ui &ui, size_t i) { activate(ui, i); };
    message_ = &body.add<Label>("");
    message_->set_font_size(30);
    message_->set_muted(true);
    message_->set_max_lines(3);
    message_->set_text_align(Align::Center);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);
}

MusicPage::~MusicPage() { tag_cancel_.cancel(); }

void MusicPage::apply_view_prefs(Ui &ui) {
    if (view_touched_) return;
    const ViewPrefs prefs = view_prefs(s_, "music");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));
    apply_view(ui);
}

void MusicPage::sort_albums() {
    sorted_ = view_ctl_->effective_sort();
    // Name: as built (artist, then title); by date: the newest track's, undated albums last.
    std::stable_sort(listed_.begin(), listed_.end(), [this](size_t a, size_t b) {
        if (sorted_ != SortMode::Name) {
            const int64_t da = albums_[a].newest_s, db = albums_[b].newest_s;
            if (da != db) {
                if (da == 0 || db == 0) return db == 0;
                return sorted_ == SortMode::Newest ? da > db : da < db;
            }
        }
        return a < b;
    });
}

void MusicPage::apply_view(Ui &ui) {
    if (view_ == Level::Album || view_ == Level::Songs || view_ == Level::Genre) return;  // tracks: always a list
    items_->set_list(ui, view_ctl_->list());
    if (view_ != Level::Albums || view_ctl_->effective_sort() == sorted_) return;
    // Re-sorted: the same album keeps the focus (the first tiles stay first).
    const bool had = ui.has_focus_within(items_);
    const size_t at = items_->focused_index();
    if (at < lead_ || at - lead_ >= listed_.size()) {
        show_albums(ui, at, artist_);
        return;
    }
    const size_t album = listed_[at - lead_];
    show_albums(ui, 0, artist_);
    if (!had) return;
    const auto it = std::find(listed_.begin(), listed_.end(), album);
    if (it != listed_.end()) items_->focus_index(ui, lead_ + static_cast<size_t>(it - listed_.begin()));
}

void MusicPage::on_shown(Ui &ui) {
    if (!scanned_) {
        scanned_ = true;
        volumes_ = media_volumes();
        unshared_ = unshared_volumes(tv_volumes(), volumes_);
        log_unshared(unshared_);
        count_->set_text(tr("Looking for music…"));
        scan();
    }
    if (view_ == Level::Albums && artist_ < 0) show_albums(ui, 0);
}

void MusicPage::update(Ui &ui, float dt) {
    Page::update(ui, dt);
    poll_ += dt;
    if (poll_ < kPollSeconds || !scanned_) return;
    poll_ = 0;
    if (tagging_ && view_ == Level::Albums && artist_ < 0 && !scanning_) count_->set_text(albums_count());
    if (tags_need_vlc_ && !tagging_ && s_.vlc != nullptr) read_tags_start();  // libVLC runs now
    auto vols = media_volumes();
    auto unshared = unshared_volumes(tv_volumes(), vols);
    log_unshared(unshared);
    const bool same = same_volumes(vols, volumes_);
    if (same && same_volumes(unshared, unshared_)) return;
    unshared_ = std::move(unshared);
    if (same) {  // only the note about drives the TV did not share changed
        message_->set_text(empty_text());
        return;
    }
    volumes_ = std::move(vols);
    tag_cancel_.cancel();  // other tracks now
    ++tag_gen_;
    tagging_ = false;
    save_cache();
    show_albums(ui, 0);
    scan();
}

void MusicPage::scan() {
    if (scanning_) return;
    scanning_ = true;
    auto vols = volumes_;
    wnk::async::run_then_post<std::vector<Album>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [vols](const wnk::async::CancellationToken &) {
            return build_albums(scan_files(vols, {platform::FileKind::Audio, platform::FileKind::Image}, 5, 40000));
        },
        [this](std::vector<Album> albums) {
            scanning_ = false;
            albums_ = std::move(albums);
            artists_ = group_artists(albums_);
            WNK_LOGI(kCat, "%zu albums, %zu artists", albums_.size(), artists_.size());
            genres_.clear();
            show_albums(s_.ctx->ui(), 0);  // indexes changed: back to the start
            read_tags_start();
        });
}

void MusicPage::read_tags_start() {
    tag_cancel_.cancel();
    tag_cancel_ = wnk::async::CancellationSource{};
    const uint64_t gen = ++tag_gen_;
    tagging_ = true;
    tags_need_vlc_ = false;
    if (!cache_loaded_) {  // the cache file first (once)
        wnk::async::run_then_post<TagCache>(
            s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), tag_cancel_.token(),
            [file = s_.tags_file](const wnk::async::CancellationToken &) {
                return file.empty() ? TagCache{} : load_tag_cache(file);
            },
            [this, gen](TagCache cache) {
                if (gen != tag_gen_) return;
                WNK_LOGI(kCat, "tag cache: %zu tracks", cache.size());
                cache_ = std::move(cache);
                cache_loaded_ = true;
                read_tags_start();
            });
        return;
    }
    tag_todo_.clear();
    tag_next_ = tag_saved_at_ = 0;
    for (const auto &a : albums_)
        for (const auto &t : a.tracks)
            if (cached_tags(cache_, t) == nullptr) tag_todo_.push_back(t);
    WNK_LOGI(kCat, "tags: %zu tracks to read", tag_todo_.size());
    if (!tag_todo_.empty() && s_.vlc != nullptr) {  // the genres in the cache meanwhile
        genres_ = group_genres(albums_, cache_);
        if (view_ == Level::Albums && artist_ < 0) {
            const bool had = s_.ctx->ui().has_focus_within(items_);
            const size_t at = items_->focused_index(), lead = lead_;
            show_albums(s_.ctx->ui(), 0);
            if (had) items_->focus_index(s_.ctx->ui(), at < lead ? at : at + lead_ - lead);
        }
    }
    read_tags_next();
}

void MusicPage::read_tags_next() {
    if (tag_next_ >= tag_todo_.size() || s_.vlc == nullptr) {
        tags_need_vlc_ = tag_next_ < tag_todo_.size();
        tags_done();
        return;
    }
    const size_t end = std::min(tag_next_ + kTagChunk, tag_todo_.size());
    std::vector<std::string> paths;
    for (size_t k = tag_next_; k < end; ++k) paths.push_back(tag_todo_[k].path);
    wnk::async::run_then_post<std::vector<TrackTags>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), tag_cancel_.token(),
        [vlc = hold_vlc(s_.vlc), paths](const wnk::async::CancellationToken &cancel) {
            return read_tags(vlc.get(), paths, [&cancel] { return cancel.cancelled(); });
        },
        [this, gen = tag_gen_, end](std::vector<TrackTags> tags) {
            if (gen != tag_gen_ || tags.size() != end - tag_next_) return;
            for (size_t k = 0; k < tags.size(); ++k) cache_tags(&cache_, tag_todo_[tag_next_ + k], std::move(tags[k]));
            tag_next_ = end;
            cache_dirty_ = true;
            if (tag_next_ - tag_saved_at_ >= kTagSaveEvery) {
                tag_saved_at_ = tag_next_;
                save_cache();
            }
            read_tags_next();
        });
}

void MusicPage::tags_done() {
    tagging_ = false;
    save_cache();
    genres_ = group_genres(albums_, cache_);
    WNK_LOGI(kCat, "%zu genres", genres_.size());
    Ui &ui = s_.ctx->ui();
    const bool had = ui.has_focus_within(items_);
    const size_t at = items_->focused_index();
    if (view_ == Level::Albums && artist_ < 0) {
        const size_t lead = lead_;
        show_albums(ui, 0);
        if (had) items_->focus_index(ui, at < lead ? at : at + lead_ - lead);  // the same tile
    } else if (view_ == Level::Genres) {
        show_genres(ui, had ? at : 0);
    }
}

void MusicPage::save_cache() {
    if (s_.tags_file.empty() || !cache_dirty_) return;
    cache_dirty_ = false;
    auto copy = std::make_shared<TagCache>(cache_);
    const uint64_t seq = ++save_seq_;
    s_.ctx->pool().submit([copy, seq, file = s_.tags_file, state = save_state_](const wnk::async::CancellationToken &) {
        std::lock_guard<std::mutex> lock(state->mu);
        if (seq <= state->written) return;
        if (!save_tag_cache(file, *copy)) WNK_LOGW(kCat, "tag cache not saved");
        state->written = seq;
    });
}

std::vector<MusicPage::Lead> MusicPage::leads_for(int artist) const {
    if (albums_.empty()) return {};
    if (artist >= 0) return {Lead::PlayAll};
    std::vector<Lead> out = {Lead::Shuffle, Lead::Songs};
    if (artists_.size() > 1) out.push_back(Lead::Artists);
    if (!genres_.empty() || (tagging_ && s_.vlc != nullptr)) out.push_back(Lead::Genres);
    return out;
}

size_t MusicPage::lead_index(Lead l) const {
    const auto leads = leads_for(-1);
    const auto it = std::find(leads.begin(), leads.end(), l);
    return it == leads.end() ? 0 : static_cast<size_t>(it - leads.begin());
}

std::string MusicPage::albums_count() const {
    size_t tracks = 0;
    for (const size_t i : listed_) tracks += albums_[i].tracks.size();
    std::string text = trn("{n} album", "{n} albums", static_cast<int64_t>(listed_.size())) + " · " +
                       trn("{n} track", "{n} tracks", static_cast<int64_t>(tracks));
    if (tagging_ && artist_ < 0 && !tag_todo_.empty() && s_.vlc != nullptr)
        text += " · " + tr("reading tags, {percent} %",
                           {{"percent", std::to_string(tag_next_ * 100 / tag_todo_.size())}});
    return text;
}

void MusicPage::add_crumb(Ui &ui, const std::string &text, bool current) {
    (void)ui;
    if (!crumbs_->children().empty()) {
        ui::add_crumb_chevron(*crumbs_);
    }
    ui::add_crumb(*crumbs_, text, current);
}

void MusicPage::show_albums(Ui &ui, size_t focus, int artist) {
    view_ = Level::Albums;
    album_ = -1;
    artist_ = artist >= 0 && artist < static_cast<int>(artists_.size()) ? artist : -1;
    crumbs_->clear_children();
    listed_.clear();
    if (artist_ < 0) {
        add_crumb(ui, tr("Music"), true);
        for (size_t i = 0; i < albums_.size(); ++i) listed_.push_back(i);
    } else {
        add_crumb(ui, tr("Music"), false);
        add_crumb(ui, tr("Artists"), false);
        add_crumb(ui, artists_[static_cast<size_t>(artist_)].name, true);
        listed_ = artists_[static_cast<size_t>(artist_)].albums;
    }
    leads_ = leads_for(artist_);
    lead_ = leads_.size();
    view_ctl_->set_visible(true);
    view_ctl_->set_dates_available(std::any_of(listed_.begin(), listed_.end(), [this](size_t i) { return albums_[i].newest_s > 0; }));
    sort_albums();
    if (!scanning_ || artist_ >= 0) count_->set_text(albums_count());
    const size_t n = listed_.empty() ? 0 : listed_.size() + lead_;
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    leave_if_empty(ui, n);
    items_->set_specs(ui, n, [this, now](size_t i) {
        TileSpec t;
        if (i < lead_) {
            switch (leads_[i]) {
            case Lead::Shuffle:
                t.title = tr("Shuffle all");
                t.subtitle = tr("Every track on your drives");
                t.icon_url = ui::icon("music");
                break;
            case Lead::PlayAll:
                t.title = tr("Play all");
                t.subtitle = tr("Every album, in order");
                t.icon_url = ui::icon("music");
                break;
            case Lead::Songs: {
                size_t n = 0;
                for (const auto &a : albums_) n += a.tracks.size();
                t.title = tr("Songs");
                t.subtitle = trn("{n} song, by name", "{n} songs, by name", static_cast<int64_t>(n));
                t.icon_url = ui::icon("playlist");
                break;
            }
            case Lead::Artists:
                t.title = tr("Artists");
                t.subtitle = trn("{n} artist", "{n} artists", static_cast<int64_t>(artists_.size()));
                t.icon_url = ui::icon("music");
                break;
            case Lead::Genres:
                t.title = tr("Genres");
                t.subtitle = tagging_ ? tr("Reading the tracks' tags…")
                                      : trn("{n} genre", "{n} genres", static_cast<int64_t>(genres_.size()));
                t.icon_url = ui::icon("music");
                break;
            }
            t.tint = col::accent_tint;
            return t;
        }
        const Album &a = albums_[listed_[i - lead_]];
        t.title = a.title;
        t.subtitle = (a.artist.empty() || artist_ >= 0 ? std::string() : a.artist + " · ") +
                     trn("{n} track", "{n} tracks", static_cast<int64_t>(a.tracks.size()));
        t.meta = date_text(a.newest_s, now);
        if (a.cover.empty()) t.icon_url = ui::icon("music"); else t.image_url = file_url(a.cover);
        t.tint = ui::tint_for(a.folder);
        return t;
    }, view_ctl_->list());
    message_->set_text(empty_text());
    message_->set_visible(n == 0);
    if (n > 0) {
        const bool back = take_focus_back(ui);  // opened empty, the focus left on the rail
        if (back || ui.has_focus_within(this)) items_->focus_index(ui, std::min(focus, n - 1));
    }
}

std::string MusicPage::empty_text() const {
    if (volumes_.empty() && !unshared_.empty()) return unshared_text(unshared_) + ".\n" + unshared_hint(unshared_);
    if (volumes_.empty()) return tr("Plug in a USB drive with music: each folder of songs shows up as an album.");
    return scanning_ ? tr("Looking for music…") : tr("No music found on the drives.");
}

void MusicPage::show_artists(Ui &ui, size_t focus) {
    view_ = Level::Artists;
    album_ = -1;
    crumbs_->clear_children();
    add_crumb(ui, tr("Music"), false);
    add_crumb(ui, tr("Artists"), true);
    count_->set_text(trn("{n} artist", "{n} artists", static_cast<int64_t>(artists_.size())));
    view_ctl_->set_visible(true);
    view_ctl_->set_dates_available(false);
    items_->set_specs(ui, artists_.size(), [this](size_t i) {
        const Artist &ar = artists_[i];
        TileSpec t;
        t.title = ar.name;
        t.subtitle = trn("{n} album", "{n} albums", static_cast<int64_t>(ar.albums.size()));
        // The first album with a cover stands for the artist.
        for (const size_t k : ar.albums)
            if (!albums_[k].cover.empty()) {
                t.image_url = file_url(albums_[k].cover);
                break;
            }
        if (t.image_url.empty()) t.icon_url = ui::icon("music");
        t.tint = ui::tint_for(ar.name);
        return t;
    }, view_ctl_->list());
    message_->set_visible(false);
    if (!artists_.empty()) items_->focus_index(ui, std::min(focus, artists_.size() - 1));
}

void MusicPage::show_album(Ui &ui, size_t index) {
    if (index >= albums_.size()) return;
    view_ = Level::Album;
    album_ = static_cast<int>(index);
    const Album &a = albums_[index];
    crumbs_->clear_children();
    add_crumb(ui, tr("Music"), false);
    if (artist_ >= 0) add_crumb(ui, tr("Artists"), false);
    add_crumb(ui, a.artist.empty() ? a.title : a.artist + " · " + a.title, true);
    count_->set_text(trn("{n} track", "{n} tracks", static_cast<int64_t>(a.tracks.size())));
    tags_.assign(a.tracks.size(), TrackTags{});
    order_.resize(a.tracks.size());
    for (size_t k = 0; k < order_.size(); ++k) order_[k] = k;
    // Titles, numbers and lengths from the tracks' tags: the cache's, else read on a worker (libVLC).
    bool all_cached = !a.tracks.empty();
    for (size_t k = 0; k < a.tracks.size(); ++k) {
        if (const TrackTags *t = cached_tags(cache_, a.tracks[k])) tags_[k] = *t; else all_cached = false;
    }
    if (all_cached) order_ = tag_order(tags_);
    if (!all_cached && s_.vlc != nullptr) {
        std::vector<std::string> paths;
        for (const auto &tr : a.tracks) paths.push_back(tr.path);
        const int which = album_;
        wnk::async::run_then_post<std::vector<TrackTags>>(
            s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
            [vlc = hold_vlc(s_.vlc), paths](const wnk::async::CancellationToken &cancel) {
                return read_tags(vlc.get(), paths, [&cancel] { return cancel.cancelled(); });
            },
            [this, which](std::vector<TrackTags> tags) {
                if (album_ != which || tags.size() != tags_.size()) return;  // another album meanwhile
                for (size_t k = 0; k < tags.size(); ++k) cache_tags(&cache_, albums_[static_cast<size_t>(which)].tracks[k], tags[k]);
                cache_dirty_ = true;
                tags_ = std::move(tags);
                order_ = tag_order(tags_);
                Ui &u = s_.ctx->ui();
                const bool had = u.has_focus_within(items_);
                const size_t at = items_->focused_index();
                show_tracks(u);
                if (had && !u.pointer_active()) items_->focus_index(u, at);  // the pointer: where the wheel left it
            });
    }
    view_ctl_->set_visible(false);  // an album's tracks: a list, in its own order
    show_tracks(ui);
    message_->set_visible(false);
    items_->focus_index(ui, 0);
}

void MusicPage::show_tracks(Ui &ui) {
    const Album &a = albums_[static_cast<size_t>(album_)];
    items_->set_specs(ui, a.tracks.size(), [this](size_t i) {
        const Album &al = albums_[static_cast<size_t>(album_)];
        const size_t k = order_[i];
        const auto &tr = al.tracks[k];
        const TrackTags &tg = tags_[k];
        TileSpec t;
        t.title = tg.title.empty() ? display_name(tr.name) : (tg.number > 0 ? std::to_string(tg.number) + ". " : "") + tg.title;
        t.subtitle = tg.artist.empty() ? extension_upper(tr.name) + " · " + format_bytes(tr.size) : tg.artist;
        if (tg.duration_ms > 0) t.corner = clock_text(tg.duration_ms);
        if (al.cover.empty()) t.icon_url = ui::icon("music"); else t.image_url = file_url(al.cover);
        t.tint = ui::tint_for(al.folder);
        return t;
    }, true);
}

void MusicPage::show_songs(Ui &ui, size_t focus) {
    view_ = Level::Songs;
    album_ = -1;
    artist_ = -1;
    crumbs_->clear_children();
    add_crumb(ui, tr("Music"), false);
    add_crumb(ui, tr("Songs"), true);
    songs_.clear();
    for (size_t a = 0; a < albums_.size(); ++a)
        for (size_t k = 0; k < albums_[a].tracks.size(); ++k) songs_.emplace_back(a, k);
    std::stable_sort(songs_.begin(), songs_.end(), [this](const auto &x, const auto &y) {
        return platform::natural_less(display_name(albums_[x.first].tracks[x.second].name),
                                      display_name(albums_[y.first].tracks[y.second].name));
    });
    count_->set_text(trn("{n} song", "{n} songs", static_cast<int64_t>(songs_.size())));
    view_ctl_->set_visible(false);  // a list, by name
    items_->set_specs(ui, songs_.size(), [this](size_t i) {
        const Album &al = albums_[songs_[i].first];
        const auto &f = al.tracks[songs_[i].second];
        TileSpec t;
        t.title = display_name(f.name);
        t.subtitle = al.artist.empty() ? al.title : al.title + " · " + al.artist;
        t.meta = extension_upper(f.name) + " · " + format_bytes(f.size);
        if (al.cover.empty()) t.icon_url = ui::icon("music"); else t.image_url = file_url(al.cover);
        t.tint = ui::tint_for(al.folder);
        return t;
    }, true);
    message_->set_visible(false);
    if (!songs_.empty()) items_->focus_index(ui, std::min(focus, songs_.size() - 1));
}

void MusicPage::show_genres(Ui &ui, size_t focus) {
    view_ = Level::Genres;
    album_ = -1;
    artist_ = -1;
    crumbs_->clear_children();
    add_crumb(ui, tr("Music"), false);
    add_crumb(ui, tr("Genres"), true);
    count_->set_text(trn("{n} genre", "{n} genres", static_cast<int64_t>(genres_.size())));
    view_ctl_->set_visible(true);
    view_ctl_->set_dates_available(false);
    items_->set_specs(ui, genres_.size(), [this](size_t i) {
        const Genre &g = genres_[i];
        TileSpec t;
        t.title = g.name;
        t.subtitle = trn("{n} song", "{n} songs", static_cast<int64_t>(g.tracks.size()));
        // The first album with a cover stands for the genre.
        for (const auto &[al, tk] : g.tracks)
            if (!albums_[al].cover.empty()) {
                t.image_url = file_url(albums_[al].cover);
                break;
            }
        if (t.image_url.empty()) t.icon_url = ui::icon("music");
        t.tint = ui::tint_for(g.name);
        return t;
    }, view_ctl_->list());
    message_->set_text(tagging_ ? tr("Reading the tracks' tags…") : tr("No genres in the tracks' tags."));
    message_->set_visible(genres_.empty());
    if (!genres_.empty()) items_->focus_index(ui, std::min(focus, genres_.size() - 1));
}

void MusicPage::show_genre(Ui &ui, size_t genre, size_t focus) {
    if (genre >= genres_.size()) return;
    view_ = Level::Genre;
    genre_ = static_cast<int>(genre);
    genre_tracks_ = genres_[genre].tracks;  // kept as shown, whatever a later tag pass finds
    crumbs_->clear_children();
    add_crumb(ui, tr("Music"), false);
    add_crumb(ui, tr("Genres"), false);
    add_crumb(ui, genres_[genre].name, true);
    count_->set_text(trn("{n} song", "{n} songs", static_cast<int64_t>(genre_tracks_.size())));
    view_ctl_->set_visible(false);  // a list, in album order
    items_->set_specs(ui, genre_tracks_.size() + 1, [this](size_t i) {
        TileSpec t;
        if (i == 0) {
            t.title = tr("Shuffle");
            t.subtitle = trn("{n} song", "{n} songs", static_cast<int64_t>(genre_tracks_.size()));
            t.icon_url = ui::icon("music");
            t.tint = col::accent_tint;
            return t;
        }
        const Album &al = albums_[genre_tracks_[i - 1].first];
        const auto &f = al.tracks[genre_tracks_[i - 1].second];
        const TrackTags *tg = cached_tags(cache_, f);
        t.title = tg && !tg->title.empty() ? tg->title : display_name(f.name);
        const std::string artist = tg && !tg->artist.empty() ? tg->artist : al.artist;
        const std::string album = tg && !tg->album.empty() ? tg->album : al.title;
        t.subtitle = artist.empty() ? album : artist + " · " + album;
        if (tg && tg->duration_ms > 0) t.corner = clock_text(tg->duration_ms);
        if (al.cover.empty()) t.icon_url = ui::icon("music"); else t.image_url = file_url(al.cover);
        t.tint = ui::tint_for(al.folder);
        return t;
    }, true);
    message_->set_visible(false);
    items_->focus_index(ui, std::min(focus, genre_tracks_.size()));
}

void MusicPage::activate(Ui &ui, size_t i) {
    if (view_ == Level::Artists) {
        if (i < artists_.size()) show_albums(ui, 0, static_cast<int>(i));
        return;
    }
    if (view_ == Level::Genres) {
        if (i < genres_.size()) show_genre(ui, i, 0);
        return;
    }
    if (view_ == Level::Genre) {  // Shuffle, or the list from the song chosen
        if (genre_tracks_.empty()) return;
        std::vector<platform::FileEntry> queue;
        for (const auto &[al, tk] : genre_tracks_) queue.push_back(albums_[al].tracks[tk]);
        if (i == 0) {
            std::mt19937 rng{std::random_device{}()};
            const size_t first = std::uniform_int_distribution<size_t>(0, queue.size() - 1)(rng);
            s_.play_queue(std::move(queue), first, true);
        } else if (i - 1 < queue.size()) {
            s_.play_queue(std::move(queue), i - 1, false);
        }
        return;
    }
    if (view_ == Level::Albums) {
        if (i < lead_) {
            switch (leads_[i]) {
            case Lead::Shuffle:
            case Lead::PlayAll: {  // shuffle everything, or play the artist's albums in order
                std::vector<platform::FileEntry> all;
                for (const size_t k : listed_) all.insert(all.end(), albums_[k].tracks.begin(), albums_[k].tracks.end());
                if (all.empty()) return;
                // Shuffle: from a random track (the Queue tab can put them back in order).
                const bool shuffle = leads_[i] == Lead::Shuffle;
                std::mt19937 rng{std::random_device{}()};
                const size_t first = shuffle ? std::uniform_int_distribution<size_t>(0, all.size() - 1)(rng) : 0;
                s_.play_queue(std::move(all), first, shuffle);
                return;
            }
            case Lead::Songs: show_songs(ui, 0); return;
            case Lead::Artists: show_artists(ui, 0); return;
            case Lead::Genres: show_genres(ui, 0); return;
            }
            return;
        }
        if (i - lead_ < listed_.size()) show_album(ui, listed_[i - lead_]);
        return;
    }
    if (view_ == Level::Songs) {  // the list from the song chosen
        if (i >= songs_.size()) return;
        std::vector<platform::FileEntry> queue;
        for (const auto &[al, tk] : songs_) queue.push_back(albums_[al].tracks[tk]);
        s_.play_queue(std::move(queue), i, false);
        return;
    }
    // The album in the order shown, from the track chosen.
    const Album &a = albums_[static_cast<size_t>(album_)];
    if (i >= a.tracks.size()) return;
    std::vector<platform::FileEntry> queue;
    for (const size_t k : order_) queue.push_back(a.tracks[k]);
    s_.play_queue(std::move(queue), i, false);
}

bool MusicPage::on_action(Ui &ui, const input::ActionEvent &e) {
    if (view_ != Level::Album && view_ != Level::Songs && view_ != Level::Genre && view_ctl_->handle_key(ui, e)) return true;  // Green: view; Yellow: sort
    if (e.action != input::Action::Back || (view_ == Level::Albums && artist_ < 0)) return Page::on_action(ui, e);
    if (e.phase != input::Phase::Press) return true;
    // Back retraces: album → its list, artist's albums → artists, genre → genres, the rest → all albums.
    if (view_ == Level::Album) {
        const size_t at = static_cast<size_t>(std::find(listed_.begin(), listed_.end(), static_cast<size_t>(album_)) - listed_.begin());
        show_albums(ui, at + lead_, artist_);
    } else if (view_ == Level::Albums) {
        show_artists(ui, static_cast<size_t>(artist_));
    } else if (view_ == Level::Songs) {
        show_albums(ui, lead_index(Lead::Songs));
    } else if (view_ == Level::Genre) {
        show_genres(ui, static_cast<size_t>(genre_));
    } else if (view_ == Level::Genres) {
        show_albums(ui, lead_index(Lead::Genres));
    } else {
        show_albums(ui, lead_index(Lead::Artists));
    }
    return true;
}

}  // namespace vplayer
