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
std::string file_url(const std::string &path) { return path.empty() ? std::string() : "file://" + path; }
}  // namespace

MusicPage::MusicPage(Services &services) : s_(services) {
    name = "page.music";
    auto &col = add<Column>(24);
    auto &header = col.add<Row>(12);
    header.set_height(Dim::fixed(52));
    crumbs_ = &header.add<Row>(10);
    crumbs_->set_align(Align::Start, Align::Center);
    header.add<View>().set_width(Dim::fill());
    count_ = &header.add<Label>("");
    count_->set_font_size(20);
    count_->set_muted(true);
    count_->set_align(Align::End, Align::Center);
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
    items_->on_activate = [this](Ui &ui, size_t i) { activate(ui, i); };
    message_ = &body.add<Label>("");
    message_->set_font_size(24);
    message_->set_muted(true);
    message_->set_max_lines(3);
    message_->set_text_align(Align::Center);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);
}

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
    if (view_ == Level::Album) return;  // tracks: always a list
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
            show_albums(s_.ctx->ui(), 0);  // indexes changed: back to the start
        });
}

void MusicPage::add_crumb(Ui &ui, const std::string &text, bool current) {
    (void)ui;
    if (!crumbs_->children().empty()) {
        auto &chev = crumbs_->add<ImageView>(ui::icon("chevron-right"));
        chev.set_size(22, 22);
        chev.set_fit(ImageFit::Contain);
        chev.set_align(Align::Start, Align::Center);
    }
    auto &c = crumbs_->add<Chip>(text, current ? ui::Color::hex(0x2A2A31FF) : col::surface, 21, current);
    c.set_color(current ? col::text : col::text_soft);
    c.set_align(Align::Start, Align::Center);
}

void MusicPage::show_albums(Ui &ui, size_t focus, int artist) {
    view_ = Level::Albums;
    album_ = -1;
    artist_ = artist >= 0 && artist < static_cast<int>(artists_.size()) ? artist : -1;
    crumbs_->clear_children();
    listed_.clear();
    size_t tracks = 0;
    if (artist_ < 0) {
        add_crumb(ui, tr("Music"), true);
        for (size_t i = 0; i < albums_.size(); ++i) listed_.push_back(i);
        lead_ = albums_.empty() ? 0 : artists_.size() > 1 ? 2 : 1;  // Shuffle all, Artists
    } else {
        add_crumb(ui, tr("Music"), false);
        add_crumb(ui, tr("Artists"), false);
        add_crumb(ui, artists_[static_cast<size_t>(artist_)].name, true);
        listed_ = artists_[static_cast<size_t>(artist_)].albums;
        lead_ = 1;  // Play all
    }
    for (const size_t i : listed_) tracks += albums_[i].tracks.size();
    view_ctl_->set_visible(true);
    view_ctl_->set_dates_available(std::any_of(listed_.begin(), listed_.end(), [this](size_t i) { return albums_[i].newest_s > 0; }));
    sort_albums();
    if (!scanning_ || artist_ >= 0)
        count_->set_text(trn("{n} album", "{n} albums", static_cast<int64_t>(listed_.size())) + " · " +
                         trn("{n} track", "{n} tracks", static_cast<int64_t>(tracks)));
    const size_t n = listed_.empty() ? 0 : listed_.size() + lead_;
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    items_->set_specs(ui, n, [this, now](size_t i) {
        TileSpec t;
        if (i < lead_) {
            if (i == 0) {
                t.title = artist_ < 0 ? tr("Shuffle all") : tr("Play all");
                t.subtitle = artist_ < 0 ? tr("Every track on your drives") : tr("Every album, in order");
                t.icon_url = ui::icon("music");
            } else {
                t.title = tr("Artists");
                t.subtitle = trn("{n} artist", "{n} artists", static_cast<int64_t>(artists_.size()));
                t.icon_url = ui::icon("music");
            }
            t.tint = ui::Color::hex(0x3A2410FF);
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
    if (n > 0 && ui.has_focus_within(this)) items_->focus_index(ui, std::min(focus, n - 1));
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
    // Titles, numbers and lengths from the tracks' tags, read on a worker (libVLC).
    if (s_.vlc != nullptr) {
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
                tags_ = std::move(tags);
                order_ = tag_order(tags_);
                Ui &u = s_.ctx->ui();
                const bool had = u.has_focus_within(items_);
                const size_t at = items_->focused_index();
                show_tracks(u);
                if (had) items_->focus_index(u, at);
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

void MusicPage::activate(Ui &ui, size_t i) {
    if (view_ == Level::Artists) {
        if (i < artists_.size()) show_albums(ui, 0, static_cast<int>(i));
        return;
    }
    if (view_ == Level::Albums) {
        if (i == 0 && lead_ > 0) {  // shuffle everything, or play the artist's albums in order
            std::vector<platform::FileEntry> all;
            for (const size_t k : listed_) all.insert(all.end(), albums_[k].tracks.begin(), albums_[k].tracks.end());
            if (all.empty()) return;
            if (artist_ < 0) std::shuffle(all.begin(), all.end(), std::mt19937{std::random_device{}()});
            s_.play_queue(std::move(all), 0);
            return;
        }
        if (i == 1 && lead_ == 2) {
            show_artists(ui, 0);
            return;
        }
        if (i >= lead_ && i - lead_ < listed_.size()) show_album(ui, listed_[i - lead_]);
        return;
    }
    // The album in the order shown, from the track chosen.
    const Album &a = albums_[static_cast<size_t>(album_)];
    if (i >= a.tracks.size()) return;
    std::vector<platform::FileEntry> queue;
    for (const size_t k : order_) queue.push_back(a.tracks[k]);
    s_.play_queue(std::move(queue), i);
}

bool MusicPage::on_action(Ui &ui, const input::ActionEvent &e) {
    if (view_ != Level::Album && view_ctl_->handle_key(ui, e)) return true;  // Green: view; Yellow: sort
    if (e.action != input::Action::Back || (view_ == Level::Albums && artist_ < 0)) return Page::on_action(ui, e);
    if (e.phase != input::Phase::Press) return true;
    // Back retraces: album → its list, artist's albums → artists, artists → all albums.
    if (view_ == Level::Album) {
        const size_t at = static_cast<size_t>(std::find(listed_.begin(), listed_.end(), static_cast<size_t>(album_)) - listed_.begin());
        show_albums(ui, at + lead_, artist_);
    } else if (view_ == Level::Albums) {
        show_artists(ui, static_cast<size_t>(artist_));
    } else {
        show_albums(ui, 1);
    }
    return true;
}

}  // namespace vplayer
