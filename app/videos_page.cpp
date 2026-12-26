// SPDX-License-Identifier: GPL-3.0-or-later
#include "videos_page.hpp"

#include "ui/dialogs.hpp"
#include "kit_compat/cell_refresh.hpp"
#include "library.hpp"
#include "thumbnails.hpp"
#include "tr.hpp"

#include "wnk/log.hpp"
#include "wnk/ui/navigation.hpp"

#include <algorithm>
#include <ctime>

namespace vplayer {

using namespace wnk::ui;
namespace input = wnk::input;
namespace platform = wnk::platform;
using vplayer::ui::TileSpec;
namespace col = vplayer::ui::col;

namespace {
constexpr const char *kCat = "videos";
constexpr float kPollSeconds = 2;

std::string folder_name(const std::string &path) {
    const size_t slash = path.rfind('/');
    const std::string folder = slash == std::string::npos ? std::string() : path.substr(0, slash);
    return folder.substr(folder.rfind('/') + 1);
}

// "S1 E2"; "E2" without a season.
std::string episode_label(const std::pair<int, int> &n) {
    return (n.first > 0 ? "S" + std::to_string(n.first) + " " : std::string()) + "E" + std::to_string(n.second);
}
}  // namespace

VideosPage::VideosPage(Services &services) : s_(services) {
    name = "page.videos";
    auto &col = add<Column>(24);
    const ui::PageHeader page_header = ui::add_page_header(col);
    crumbs_ = page_header.crumbs;
    count_ = page_header.count;
    auto &header = *page_header.tools;
    view_ctl_ = &header.add<ui::ViewControls>("videos", [this](Ui &u, bool, SortMode) {
        view_touched_ = true;
        store_view_prefs(s_, "videos", view_ctl_->list(), view_ctl_->sort());
        apply_view(u);
    });
    const ViewPrefs prefs = view_prefs(s_, "videos");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));

    auto &body = col.add<View>();
    body.set_height(Dim::fill());
    items_ = &body.add<ui::ItemsView>("videos");
    main_items_ = items_;
    items_->on_activate = [this](Ui &ui, size_t i) { activate(ui, i); };
    items_->has_menu = [this](size_t i) { return has_menu(i); };
    items_->on_menu = [this](Ui &ui, size_t i) { item_menu(ui, i); };
    message_ = &body.add<Label>("");
    message_->set_font_size(30);
    message_->set_muted(true);
    message_->set_max_lines(3);
    message_->set_text_align(Align::Center);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);
}

void VideosPage::apply_view_prefs(Ui &ui) {
    if (view_touched_) return;
    const ViewPrefs prefs = view_prefs(s_, "videos");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));
    apply_view(ui);
}

void VideosPage::sort_items() {
    sorted_ = view_ctl_->effective_sort();
    listed_.resize(items_all_.size());
    for (size_t i = 0; i < listed_.size(); ++i) listed_[i] = i;  // by name, as grouped
    if (sorted_ == SortMode::Name) return;
    std::stable_sort(listed_.begin(), listed_.end(), [this](size_t a, size_t b) {
        const int64_t da = items_all_[a].newest_s, db = items_all_[b].newest_s;
        if (da == db) return false;
        if (da == 0 || db == 0) return db == 0;  // undated last
        return sorted_ == SortMode::Newest ? da > db : da < db;
    });
}

void VideosPage::apply_view(Ui &ui) {
    items_->set_list(ui, view_ctl_->list());
    if (show_ >= 0 || view_ctl_->effective_sort() == sorted_) return;
    const bool had = ui.has_focus_within(items_);
    const size_t at = items_->focused_index();
    const size_t item = at < listed_.size() ? listed_[at] : 0;
    show_all(ui, 0);
    if (!had) return;
    const auto it = std::find(listed_.begin(), listed_.end(), item);
    if (it != listed_.end()) items_->focus_index(ui, static_cast<size_t>(it - listed_.begin()));
}

void VideosPage::on_shown(Ui &ui) {
    if (!scanned_) {
        scanned_ = true;
        volumes_ = media_volumes();
        unshared_ = unshared_volumes(tv_volumes(), volumes_);
        count_->set_text(tr("Looking for videos…"));
        show_all(ui, 0);
        scan();
        return;
    }
    if (s_.history != nullptr && s_.history->generation() != history_gen_ && !items_all_.empty()) refresh(ui);
}

void VideosPage::update(Ui &ui, float dt) {
    Page::update(ui, dt);
    // Back from the player or a mark changed: the tiles follow. Only while the viewer is here (the
    // player covers the page meanwhile; on_shown catches up).
    const bool played = s_.history != nullptr && s_.history->generation() != history_gen_;
    if (played && ui.has_focus_within(this) && !items_all_.empty()) {
        refresh(ui);
    } else if (s_.thumbnails != nullptr && s_.thumbnails->generation() != thumbs_gen_) {
        // New thumbnails: into the tiles on screen, in place, as on Home (KIT-GAP(cell-refresh)): made
        // again, every tile would blink. Tiles made later take theirs from the factory.
        thumbs_gen_ = s_.thumbnails->generation();
        compat::for_each_live_cell(items_->collection(), [this](size_t i, View &cell) {
            const platform::FileEntry *f = tile_file(i);
            if (f == nullptr) return;
            if (const std::string url = s_.thumbnails->get(*f); !url.empty()) ui::set_thumbnail(&cell, url);
        });
    }
    poll_ += dt;
    if (poll_ < kPollSeconds || !scanned_) return;
    poll_ = 0;
    auto vols = media_volumes();
    auto unshared = unshared_volumes(tv_volumes(), vols);
    const bool same = same_volumes(vols, volumes_);
    if (same && same_volumes(unshared, unshared_)) return;
    unshared_ = std::move(unshared);
    if (same) {
        message_->set_text(empty_text());
        return;
    }
    volumes_ = std::move(vols);
    scan();
}

void VideosPage::scan() {
    if (scanning_) return;
    scanning_ = true;
    auto vols = volumes_;
    wnk::async::run_then_post<std::vector<VideoItem>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [vols](const wnk::async::CancellationToken &) {
            return group_videos(scan_files(vols, {platform::FileKind::Video}, 5, 40000));
        },
        [this](std::vector<VideoItem> items) {
            scanning_ = false;
            items_all_ = std::move(items);
            size_t shows = 0;
            for (const auto &it : items_all_) shows += it.show ? 1 : 0;
            WNK_LOGI(kCat, "%zu items, %zu shows", items_all_.size(), shows);
            show_all(s_.ctx->ui(), 0);  // indexes changed: back to the start
        });
}

std::string VideosPage::empty_text() const {
    if (volumes_.empty() && !unshared_.empty()) return unshared_text(unshared_) + ".\n" + unshared_hint(unshared_);
    if (volumes_.empty()) return tr("Plug in a USB drive with videos: series show up with their episodes together.");
    return scanning_ ? tr("Looking for videos…") : tr("No videos found on the drives.");
}

size_t VideosPage::next_episode(const VideoItem &show) const {
    for (size_t k = 0; k < show.files.size(); ++k) {
        const HistoryEntry *h = history_of(s_.history, show.files[k].path);
        if (h == nullptr || !h->watched) return k;
    }
    return 0;
}

// The file whose picture tile i shows, as show_all and show_show make them: a video, or a show's next
// episode; in a show, its next episode ("Play ...") first, then the episodes. Null past the end.
const platform::FileEntry *VideosPage::tile_file(size_t i) const {
    if (show_ < 0) {
        if (i >= listed_.size()) return nullptr;
        const VideoItem &v = items_all_[listed_[i]];
        return v.show ? &v.files[next_episode(v)] : &v.files.front();
    }
    const VideoItem &sh = items_all_[static_cast<size_t>(show_)];
    if (i == 0) return &sh.files[next_episode(sh)];
    return i - 1 < sh.files.size() ? &sh.files[i - 1] : nullptr;
}

void VideosPage::show_all(Ui &ui, size_t focus) {
    show_ = -1;
    crumbs_->clear_children();
    ui::add_crumb(*crumbs_, tr("Videos"), true);
    view_ctl_->set_visible(true);
    view_ctl_->set_dates_available(std::any_of(items_all_.begin(), items_all_.end(), [](const VideoItem &v) { return v.newest_s > 0; }));
    sort_items();
    size_t files = 0, shows = 0;
    for (const auto &it : items_all_) {
        files += it.files.size();
        shows += it.show ? 1 : 0;
    }
    if (!scanning_)
        count_->set_text(trn("{n} video", "{n} videos", static_cast<int64_t>(files)) +
                         (shows > 0 ? " · " + trn("{n} show", "{n} shows", static_cast<int64_t>(shows)) : std::string()));
    if (s_.history != nullptr) history_gen_ = s_.history->generation();
    if (s_.thumbnails != nullptr) thumbs_gen_ = s_.thumbnails->generation();
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    leave_if_empty(ui, listed_.size());
    items_->set_specs(ui, listed_.size(), [this, now](size_t i) {
        const VideoItem &v = items_all_[listed_[i]];
        if (!v.show) {
            const auto &f = v.files.front();
            TileSpec t = entry_tile(f, s_.thumbnails);
            t.subtitle = folder_name(f.path) + " · " + format_bytes(f.size);
            mark_played(&t, history_of(s_.history, f.path));
            if (has_menu(i)) t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
            return t;
        }
        // A show: its next episode's picture, how many are watched.
        size_t watched = 0;
        for (const auto &f : v.files) {
            const HistoryEntry *h = history_of(s_.history, f.path);
            watched += h != nullptr && h->watched ? 1 : 0;
        }
        TileSpec t = entry_tile(v.files[next_episode(v)], s_.thumbnails);
        t.title = v.title;
        t.badge = tr("SHOW");
        t.subtitle = trn("{n} episode", "{n} episodes", static_cast<int64_t>(v.files.size()));
        if (watched > 0 && watched < v.files.size())
            t.subtitle += " · " + tr("{n} watched", {{"n", std::to_string(watched)}});
        t.watched = watched == v.files.size();
        t.meta = date_text(v.newest_s, now);
        t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
        return t;
    }, view_ctl_->list());
    message_->set_text(empty_text());
    message_->set_visible(listed_.empty());
    if (!listed_.empty()) {
        const bool back = take_focus_back(ui);  // opened empty, the focus left on the rail
        if (back || ui.has_focus_within(this)) items_->focus_index(ui, std::min(focus, listed_.size() - 1));
    }
}

void VideosPage::show_show(Ui &ui, size_t item, size_t focus) {
    if (item >= items_all_.size() || !items_all_[item].show) return;
    show_ = static_cast<int>(item);
    const VideoItem &v = items_all_[item];
    crumbs_->clear_children();
    ui::add_crumb(*crumbs_, tr("Videos"), false);
    ui::add_crumb_chevron(*crumbs_);
    ui::add_crumb(*crumbs_, v.title, true);
    count_->set_text(trn("{n} episode", "{n} episodes", static_cast<int64_t>(v.files.size())));
    view_ctl_->set_visible(false);  // episodes: a list, in their order
    if (s_.history != nullptr) history_gen_ = s_.history->generation();
    if (s_.thumbnails != nullptr) thumbs_gen_ = s_.thumbnails->generation();
    // First "Continue" (the next episode not watched), then the episodes.
    items_->set_specs(ui, v.files.size() + 1, [this](size_t i) {
        const VideoItem &sh = items_all_[static_cast<size_t>(show_)];
        if (i == 0) {
            const size_t k = next_episode(sh);
            TileSpec t = entry_tile(sh.files[k], s_.thumbnails);
            t.title = tr("Play {episode}", {{"episode", episode_label(sh.numbers[k])}});
            t.subtitle = display_name(sh.files[k].name);
            t.badge.clear();
            t.meta.clear();
            mark_played(&t, history_of(s_.history, sh.files[k].path));
            t.watched = false;
            return t;
        }
        const auto &f = sh.files[i - 1];
        TileSpec t = entry_tile(f, s_.thumbnails);
        t.title = episode_label(sh.numbers[i - 1]);
        t.subtitle = display_name(f.name) + " · " + format_bytes(f.size);
        mark_played(&t, history_of(s_.history, f.path));
        t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
        return t;
    }, true);
    message_->set_visible(false);
    items_->focus_index(ui, std::min(focus, v.files.size()));
}

void VideosPage::refresh(Ui &ui) {
    const bool had = ui.has_focus_within(items_);
    const size_t at = items_->focused_index();
    if (show_ >= 0) {
        show_show(ui, static_cast<size_t>(show_), at);
    } else {
        show_all(ui, at);
    }
    if (had && !ui.pointer_active()) items_->focus_index(ui, at);
}

void VideosPage::activate(Ui &ui, size_t i) {
    if (show_ < 0) {
        if (i >= listed_.size()) return;
        const VideoItem &v = items_all_[listed_[i]];
        if (v.show) {
            show_show(ui, listed_[i], 0);
        } else if (s_.play) {
            s_.play(v.files.front());  // with its folder, as in Browse
        }
        return;
    }
    // An episode (or Continue): the show from there.
    const VideoItem &v = items_all_[static_cast<size_t>(show_)];
    const size_t k = i == 0 ? next_episode(v) : i - 1;
    if (k < v.files.size() && s_.play_queue) s_.play_queue(v.files, k, false);
}

bool VideosPage::has_menu(size_t i) const {
    if (s_.history == nullptr) return false;
    if (show_ < 0) return i < listed_.size();
    return i > 0 && i <= items_all_[static_cast<size_t>(show_)].files.size();
}

void VideosPage::item_menu(Ui &ui, size_t i) {
    if (!has_menu(i)) return;
    // The files the mark is for: a video, an episode, or a show's every episode.
    std::vector<platform::FileEntry> files;
    std::string title;
    if (show_ < 0) {
        const VideoItem &v = items_all_[listed_[i]];
        files = v.files;
        title = v.title;
    } else {
        const auto &f = items_all_[static_cast<size_t>(show_)].files[i - 1];
        files.push_back(f);
        title = display_name(f.name);
    }
    bool all = true;
    for (const auto &f : files) {
        const HistoryEntry *h = history_of(s_.history, f.path);
        all = all && h != nullptr && h->watched;
    }
    auto d = std::make_unique<Dialog>(title);
    const bool several = files.size() > 1;
    d->add_button(all ? (several ? tr("Mark all as not watched") : tr("Mark as not watched"))
                      : (several ? tr("Mark all as watched") : tr("Mark as watched")),
                  [this, files, all](Ui &u) {
                      for (const auto &f : files) s_.history->set_watched(f.path, f.name, !all, s_.ctx->pool());
                      u.toast(all ? tr("Marked as not watched") : tr("Marked as watched"));
                  });
    d->add_button(tr("Cancel"));
    vplayer::ui::show_dialog(ui, std::move(d));
}

bool VideosPage::on_action(Ui &ui, const input::ActionEvent &e) {
    if (show_ < 0 && view_ctl_->handle_key(ui, e)) return true;  // Green: view; Yellow: sort
    if (e.action != input::Action::Back || show_ < 0) return Page::on_action(ui, e);
    if (e.phase != input::Phase::Press) return true;
    const size_t item = static_cast<size_t>(show_);
    show_all(ui, 0);
    const auto it = std::find(listed_.begin(), listed_.end(), item);
    if (it != listed_.end()) items_->focus_index(ui, static_cast<size_t>(it - listed_.begin()));
    return true;
}

}  // namespace vplayer
