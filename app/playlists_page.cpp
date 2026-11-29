// SPDX-License-Identifier: GPL-3.0-or-later
#include "playlists_page.hpp"
#include "vlc_engine.hpp"

#include "library.hpp"
#include "network.hpp"
#include "tr.hpp"

#include "wnk/log.hpp"
#include "wnk/ui/navigation.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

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

constexpr const char *kCat = "playlists";
constexpr const char *kSavedKey = "playlists.saved";
constexpr size_t kMaxListBytes = 32u << 20;

struct Loaded {
    Playlist list;
    std::string error;
};

bool read_local(const std::string &path, std::string *out, std::string *error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        *error = tr("the file cannot be read");
        return false;
    }
    std::ostringstream s;
    s << f.rdbuf();
    *out = s.str();
    if (out->size() > kMaxListBytes) {
        *error = tr("the list is too large");
        return false;
    }
    return true;
}

std::string duration_text(int64_t ms) { return ms > 0 ? clock_text(ms) : std::string(); }

}  // namespace

PlaylistsPage::PlaylistsPage(Services &services) : s_(services) {
    name = "page.playlists";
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
    view_ctl_ = &header.add<ui::ViewControls>("playlists", [this](Ui &u, bool list, SortMode sort) {
        view_touched_ = true;
        store_view_prefs(s_, "playlists", list, sort);
        items_->set_list(u, list);
    });
    view_ctl_->set_dates_available(false);
    view_ctl_->set_state(view_prefs(s_, "playlists").list, SortMode::Name);

    auto &body = col.add<View>();
    body.set_height(Dim::fill());
    items_ = &body.add<ui::ItemsView>("playlists");
    items_->has_menu = [this](size_t i) { return has_menu(i); };
    items_->on_menu = [this](Ui &u, size_t i) { item_menu(u, i); };
    items_->on_activate = [this](Ui &ui, size_t i) { activate(ui, i); };
    message_ = &body.add<Label>("");
    message_->set_font_size(24);
    message_->set_muted(true);
    message_->set_max_lines(3);
    message_->set_text_align(Align::Center);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);

    hint_ = &col.add<Label>("");
    hint_->set_font_size(18);
    hint_->set_muted(true);
}

void PlaylistsPage::apply_view_prefs(Ui &ui) {
    if (view_touched_) return;
    view_ctl_->set_state(view_prefs(s_, "playlists").list, SortMode::Name);
    items_->set_list(ui, view_ctl_->list());
}

void PlaylistsPage::set_header(const std::string &crumb2, const std::string &crumb3, const std::string &count) {
    crumbs_->clear_children();
    auto crumb = [this](const std::string &text, bool last) {
        auto &c = crumbs_->add<Chip>(text, last ? ui::Color::hex(0x2A2A31FF) : col::surface, 21, last);
        c.set_color(last ? col::text : col::text_soft);
        c.set_align(Align::Start, Align::Center);
    };
    auto chevron = [this] {
        auto &c = crumbs_->add<ImageView>(ui::icon("chevron-right"));
        c.set_size(22, 22);
        c.set_fit(ImageFit::Contain);
        c.set_align(Align::Start, Align::Center);
    };
    crumb(tr("Playlists"), crumb2.empty());
    if (!crumb2.empty()) {
        chevron();
        crumb(crumb2, crumb3.empty());
    }
    if (!crumb3.empty()) {
        chevron();
        crumb(crumb3, true);
    }
    count_->set_text(count);
}

void PlaylistsPage::load_saved() {
    if (saved_loaded_) return;
    saved_loaded_ = true;
    wnk::storage::Entry e;
    auto *store = s_.ctx->store();
    if (store != nullptr && store->get(kSavedKey, &e) == wnk::storage::Status::Ok) saved_ = saved_playlists_from_json(e.value);
}

void PlaylistsPage::on_shown(Ui &ui) {
    // A list being opened (or shown) stays: showing the lists would cancel its loading.
    if (level_ != Level::Root || opening_) return;
    load_saved();
    show_root(ui, false);
    // Playlist files on the drives (a worker: drives can be slow).
    wnk::async::run_then_post<std::vector<platform::FileEntry>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [](const wnk::async::CancellationToken &) {
            return scan_files(media_volumes(), {platform::FileKind::Playlist}, 4, 20000);
        },
        [this](std::vector<platform::FileEntry> files) {
            files_ = std::move(files);
            // Not while a list opens: showing the lists would cancel its loading.
            // The focus stays where it is (the viewer may be moving along the tabs).
            if (level_ == Level::Root && !opening_) show_root(s_.ctx->ui(), s_.ctx->ui().has_focus_within(this));
        });
}

void PlaylistsPage::show_root(Ui &ui, bool focus) {
    loading_.cancel();
    opening_ = false;
    level_ = Level::Root;
    const bool had = ui.has_focus_within(this);
    const size_t at = had ? items_->focused_index() : 0;
    root_.clear();
    root_.push_back({RootItem::Kind::Add, tr("Add a playlist or IPTV list"), ""});
    const bool manageable = (s_.my_playlists != nullptr && !s_.my_playlists->empty()) || !saved_.empty();
    if (s_.my_playlists != nullptr)
        for (const auto &l : *s_.my_playlists) root_.push_back({RootItem::Kind::Mine, l.name, ""});
    for (const auto &l : saved_) root_.push_back({RootItem::Kind::Saved, l.name.empty() ? mrl_display_name(l.url) : l.name, l.url});
    for (const auto &f : files_) root_.push_back({RootItem::Kind::File, display_name(f.name), f.path});
    const size_t lists = root_.size() - 1;
    set_header("", "", trn("{n} list", "{n} lists", static_cast<int64_t>(lists)));
    items_->set_specs(root_.size(), [this](size_t i) {
        const RootItem &r = root_[i];
        TileSpec t;
        t.title = r.name;
        t.icon_url = ui::icon(r.kind == RootItem::Kind::Add ? "link" : "playlist");
        if (has_menu(i)) t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
        if (r.kind == RootItem::Kind::Add) {
            t.subtitle = tr("M3U, M3U8, PLS or XSPF address");
            t.tint = ui::Color::hex(0x3A2410FF);
        } else if (r.kind == RootItem::Kind::Mine) {
            size_t n = 0;
            for (const auto &l : *s_.my_playlists)
                if (l.name == r.name) n = l.items.size();
            t.subtitle = trn("Your playlist · {n} entry", "Your playlist · {n} entries", static_cast<int64_t>(n));
            t.tint = ui::tint_for(r.name);
        } else if (r.kind == RootItem::Kind::Saved) {
            t.subtitle = tr("{protocol} · added by address", {{"protocol", mrl_protocol(r.location)}});
        } else {
            t.subtitle = tr("{type} · on a drive", {{"type", extension_upper(r.location)}});
            t.badge = extension_upper(r.location);
        }
        return t;
    });
    message_->set_visible(false);
    hint_->set_text(manageable ? tr("Hold OK on a list for its options (rename, edit, delete), or click its three dots.") : "");
    if (focus) items_->focus_index(ui, std::min(at, root_.size() - 1));
}

void PlaylistsPage::open_list(Ui &ui, const std::string &name, const std::string &location) {
    mine_ = -1;
    loading_.cancel();
    loading_ = wnk::async::CancellationSource();
    list_name_ = name;
    list_location_ = location;
    opening_ = true;
    WNK_LOGI(kCat, "open list %s", loggable(location).c_str());
    set_header(name, "", tr("Loading…"));
    auto http = s_.ctx->http();
    wnk::async::run_then_post<Loaded>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), loading_.token(),
        [location, http](const wnk::async::CancellationToken &cancel) {
            Loaded r;
            std::string text;
            if (location.find("://") == std::string::npos) {
                if (!read_local(location, &text, &r.error)) return r;
            } else {
                if (!http) {
                    r.error = tr("this device cannot fetch addresses");
                    return r;
                }
                wnk::net::HttpRequest req;
                req.url = location;
                req.max_response_bytes = kMaxListBytes;
                req.timeout_ms = 30000;
                const auto t0 = std::chrono::steady_clock::now();
                const auto resp = http->perform(req, cancel);
                WNK_LOGI(kCat, "fetched %s: status %d, %zu bytes, %lld ms", loggable(location).c_str(), resp.status, resp.body.size(),
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                    std::chrono::steady_clock::now() - t0).count()));
                if (!resp.ok()) {
                    r.error = resp.error != wnk::net::NetError::None
                                  ? tr("network: {error}", {{"error", wnk::net::error_name(resp.error)}})
                                  : tr("the server answered {status}", {{"status", std::to_string(resp.status)}});
                    return r;
                }
                text = resp.body;
            }
            if (!parse_playlist(text, location, &r.list, &r.error) && r.error.empty()) r.error = tr("unreadable");
            return r;
        },
        [this](Loaded r) { show_list(s_.ctx->ui(), std::move(r.list), r.error); });
    (void)ui;
}

void PlaylistsPage::show_list(Ui &ui, Playlist list, const std::string &error) {
    opening_ = false;
    if (!error.empty()) {
        WNK_LOGW(kCat, "%s: %s", loggable(list_location_).c_str(), error.c_str());
        ui.toast(tr("Cannot open {name}: {error}", {{"name", list_name_}, {"error", error}}), 5000);
        show_root(ui, true);
        return;
    }
    if (list.is_stream) {  // an HLS address: it plays
        s_.play_queue({to_file_entry({list_name_, list_location_, NetEntry::Kind::Media, {}})}, 0);
        show_root(ui, true);
        return;
    }
    list_ = std::move(list);
    groups_ = list_.groups();
    WNK_LOGI(kCat, "%s: %zu entries in %zu groups", loggable(list_location_).c_str(), list_.items.size(), groups_.size());
    if (list_.items.empty()) {
        ui.toast(tr("{name} is empty.", {{"name", list_name_}}));
        show_root(ui, true);
        return;
    }
    if (groups_.size() > 1) {
        show_groups(ui, 0);
    } else {
        show_entries(ui, groups_.empty() ? std::string() : groups_[0]);
    }
}

void PlaylistsPage::show_groups(Ui &ui, size_t focus) {
    level_ = Level::Groups;
    set_header(list_name_, "",
               trn("{n} group", "{n} groups", static_cast<int64_t>(groups_.size())) + " · " +
                   trn("{n} entry", "{n} entries", static_cast<int64_t>(list_.items.size())));
    items_->set_specs(groups_.size(), [this](size_t i) {
        const std::string &g = groups_[i];
        const size_t n = static_cast<size_t>(std::count_if(list_.items.begin(), list_.items.end(),
                                                           [&](const PlaylistItem &x) { return x.group == g; }));
        TileSpec t;
        t.title = g.empty() ? tr("Other") : g;
        t.subtitle = trn("{n} entry", "{n} entries", static_cast<int64_t>(n));
        t.icon_url = ui::icon("folder");
        return t;
    });
    hint_->set_text(tr("Back: the lists"));
    items_->focus_index(ui, std::min(focus, groups_.size() - 1));
}

void PlaylistsPage::show_entries(Ui &ui, const std::string &group) {
    level_ = Level::Entries;
    group_ = group;
    shown_.clear();
    for (const auto &i : list_.items)
        if (i.group == group || groups_.size() <= 1) shown_.push_back(&i);
    set_header(list_name_, groups_.size() > 1 ? (group.empty() ? tr("Other") : group) : "",
               trn("{n} entry", "{n} entries", static_cast<int64_t>(shown_.size())));
    items_->set_specs(shown_.size(), [this](size_t i) {
        TileSpec t;
        if (has_menu(i)) t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
        const PlaylistItem &it = *shown_[i];
        t.title = it.title;
        const platform::FileKind k = platform::file_kind(it.location);
        if (!it.logo.empty()) t.logo_url = it.logo; else t.icon_url = ui::icon(k == platform::FileKind::Audio ? "music" : "film");
        t.tint = ui::tint_for(it.title);
        const std::string d = duration_text(it.duration_ms);
        t.subtitle = it.location.find("://") != std::string::npos ? mrl_protocol(it.location) : tr("File");
        if (!d.empty()) t.corner = d;
        return t;
    });
    hint_->set_text(mine_ >= 0 ? tr("Hold OK on an entry to remove it, or click its three dots. Back: the lists")
                               : groups_.size() > 1 ? tr("Back: the groups") : tr("Back: the lists"));
    items_->focus_index(ui, 0);
}

void PlaylistsPage::activate(Ui &ui, size_t i) {
    switch (level_) {
        case Level::Root: {
            if (i >= root_.size()) return;
            const RootItem r = root_[i];
            if (r.kind == RootItem::Kind::Add) {
                open_address_dialog(ui);
            } else if (r.kind == RootItem::Kind::Mine) {
                for (size_t k = 0; k < s_.my_playlists->size(); ++k) {
                    if ((*s_.my_playlists)[k].name != r.name) continue;
                    mine_ = static_cast<int>(k);
                    list_name_ = r.name;
                    list_location_.clear();
                    Playlist pl;
                    pl.items = (*s_.my_playlists)[k].items;
                    show_list(ui, std::move(pl), "");
                }
            } else {
                open_list(ui, r.name, r.location);
            }
            return;
        }
        case Level::Groups:
            if (i < groups_.size()) show_entries(ui, groups_[i]);
            return;
        case Level::Entries: {
            if (i >= shown_.size()) return;
            std::vector<platform::FileEntry> queue;
            for (const auto *it : shown_) {
                platform::FileEntry e;
                e.name = it->title;
                e.path = it->location;
                e.kind = platform::file_kind(it->location) == platform::FileKind::Audio ? platform::FileKind::Audio
                                                                                         : platform::FileKind::Video;
                queue.push_back(std::move(e));
            }
            s_.play_queue(std::move(queue), i);
            return;
        }
    }
}

bool PlaylistsPage::on_action(Ui &ui, const input::ActionEvent &e) {
    if (view_ctl_->handle_key(ui, e)) return true;  // Green: grid or list
    // Red: the focused item's options (as its "⋮").
    if (e.action == input::Action::Red && (level_ == Level::Root || level_ == Level::Entries)) {
        if (e.phase == input::Phase::Press && has_menu(items_->focused_index())) item_menu(ui, items_->focused_index());
        return true;
    }
    if (e.action != input::Action::Back || level_ == Level::Root) return Page::on_action(ui, e);
    if (e.phase != input::Phase::Press) return true;
    if (level_ == Level::Entries && groups_.size() > 1) {
        const auto it = std::find(groups_.begin(), groups_.end(), group_);
        show_groups(ui, it == groups_.end() ? 0 : static_cast<size_t>(it - groups_.begin()));
    } else {
        show_root(ui, true);
    }
    return true;
}

void PlaylistsPage::save_lists() {
    auto *store = s_.ctx->store();
    if (store == nullptr) return;
    s_.ctx->pool().submit([store, json = saved_playlists_json(saved_)](const wnk::async::CancellationToken &) {
        if (store->put(kSavedKey, json).status != wnk::storage::Status::Ok) WNK_LOGW(kCat, "lists not stored");
    });
}

void PlaylistsPage::add_address(Ui &ui, const std::string &label, const std::string &address) {
    load_saved();  // before adding to them (they load when the page is first shown)
    const std::string name = label.empty() ? mrl_display_name(address) : label;
    saved_.erase(std::remove_if(saved_.begin(), saved_.end(), [&](const SavedPlaylist &l) { return l.url == address; }),
                 saved_.end());
    saved_.push_back({name, address});
    save_lists();
    show_root(ui, true);
    open_list(ui, name, address);
}

void PlaylistsPage::open_address_dialog(Ui &ui) {
    auto d = std::make_unique<Dialog>(tr("Add a playlist or IPTV list"),
                                      tr("The list's address (M3U, M3U8, PLS or XSPF). It stays here for next time."));
    auto &url = d->body().add<TextField>("http://provider.example/playlist.m3u");
    auto &label = d->body().add<TextField>(tr("Name (optional): My TV channels"));
    d->add_button(tr("Add"), [this, &url, &label](Ui &u) {
        const std::string address = url.text();
        if (!looks_like_url(address)) {
            u.toast(tr("That does not look like an address (it needs a scheme, like http://)."));
            return;
        }
        add_address(u, label.text(), address);
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
    ui.focus(&url);
}

bool PlaylistsPage::has_menu(size_t i) const {
    if (level_ == Level::Root)
        return i < root_.size() && (root_[i].kind == RootItem::Kind::Mine || root_[i].kind == RootItem::Kind::Saved);
    return level_ == Level::Entries && mine_ >= 0 && i < shown_.size();
}

void PlaylistsPage::item_menu(Ui &ui, size_t i) {
    if (!has_menu(i)) return;
    if (level_ == Level::Entries) {
        const PlaylistItem *it = shown_[i];
        auto d = std::make_unique<Dialog>(it->title, tr("In {name}", {{"name", list_name_}}));
        d->add_button(tr("Remove from this playlist"),
                      [this, loc = it->location, title = it->title](Ui &u) { confirm_remove_entry(u, loc, title); });
        d->add_button(tr("Cancel"));
        ui.show_dialog(std::move(d));
        return;
    }
    const RootItem r = root_[i];
    const bool mine = r.kind == RootItem::Kind::Mine;
    auto d = std::make_unique<Dialog>(r.name, mine ? tr("Your playlist") : loggable(r.location));
    if (mine) {
        d->add_button(tr("Rename"), [this, name = r.name](Ui &u) { rename_mine(u, name); });
        d->add_button(tr("Delete"), [this, name = r.name](Ui &u) { confirm_delete_mine(u, name); });
    } else {
        d->add_button(tr("Edit"), [this, url = r.location, name = r.name](Ui &u) { edit_saved(u, url, name); });
        d->add_button(tr("Remove"), [this, url = r.location, name = r.name](Ui &u) { confirm_forget_saved(u, url, name); });
    }
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

void PlaylistsPage::rename_mine(Ui &ui, const std::string &name) {
    auto d = std::make_unique<Dialog>(tr("Rename {name}", {{"name", name}}));
    auto &field = d->body().add<TextField>(tr("Name"));
    field.set_text(name);
    d->add_button(tr("Save"), [this, name, &field](Ui &u) {
        const std::string to = field.text();
        if (to.empty() || to == name) return;
        for (const auto &l : *s_.my_playlists)
            if (l.name == to) {
                u.toast(tr("You have a playlist called {name} already.", {{"name", to}}));
                return;
            }
        for (auto &l : *s_.my_playlists)
            if (l.name == name) l.name = to;
        if (s_.save_my_playlists) s_.save_my_playlists();
        u.toast(tr("Renamed to {name}", {{"name", to}}));
        show_root(u, true);
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

void PlaylistsPage::edit_saved(Ui &ui, const std::string &url, const std::string &name) {
    auto d = std::make_unique<Dialog>(tr("Edit {name}", {{"name", name}}), tr("Its name, and its address (M3U, M3U8, PLS or XSPF)."));
    auto &label = d->body().add<TextField>(tr("Name"));
    label.set_text(name);
    auto &address = d->body().add<TextField>(tr("Address"));
    address.set_text(url);
    d->add_button(tr("Save"), [this, url, &label, &address](Ui &u) {
        const std::string to = address.text();
        if (!looks_like_url(to)) {
            u.toast(tr("That does not look like an address (it needs a scheme, like http://)."));
            return;
        }
        for (auto &l : saved_)
            if (l.url == url) {
                l.url = to;
                l.name = label.text().empty() ? mrl_display_name(to) : label.text();
            }
        save_lists();
        u.toast(tr("Saved"));
        show_root(u, true);
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

void PlaylistsPage::confirm_delete_mine(Ui &ui, const std::string &name) {
    auto d = std::make_unique<Dialog>(tr("Delete {name}?", {{"name", name}}), tr("Your playlist goes; the files in it are not touched."));
    d->add_button(tr("Delete"), [this, name](Ui &u) {
        auto &mine = *s_.my_playlists;
        mine.erase(std::remove_if(mine.begin(), mine.end(), [&](const MyPlaylist &l) { return l.name == name; }), mine.end());
        if (s_.save_my_playlists) s_.save_my_playlists();
        u.toast(tr("Deleted {name}", {{"name", name}}));
        show_root(u, true);
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

void PlaylistsPage::confirm_forget_saved(Ui &ui, const std::string &url, const std::string &name) {
    auto d = std::make_unique<Dialog>(tr("Remove {name}?", {{"name", name}}),
                                      tr("The list's address ({address}) leaves this tab.", {{"address", loggable(url)}}));
    d->add_button(tr("Remove"), [this, url, name](Ui &u) {
        saved_.erase(std::remove_if(saved_.begin(), saved_.end(), [&](const SavedPlaylist &l) { return l.url == url; }),
                     saved_.end());
        save_lists();
        u.toast(tr("Forgot {name}", {{"name", name}}));
        show_root(u, true);
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

void PlaylistsPage::confirm_remove_entry(Ui &ui, const std::string &location, const std::string &title) {
    auto d = std::make_unique<Dialog>(tr("Remove {name}?", {{"name", title}}),
                                      tr("From {list}. The file is not touched.", {{"list", list_name_}}));
    d->add_button(tr("Remove"), [this, location, title](Ui &u) {
        if (mine_ < 0 || mine_ >= static_cast<int>(s_.my_playlists->size())) return;
        auto &items = (*s_.my_playlists)[static_cast<size_t>(mine_)].items;
        items.erase(std::remove_if(items.begin(), items.end(), [&](const PlaylistItem &x) { return x.location == location; }),
                    items.end());
        if (s_.save_my_playlists) s_.save_my_playlists();
        u.toast(tr("Removed {name}", {{"name", title}}));
        list_.items = items;
        groups_ = list_.groups();
        if (list_.items.empty()) {
            show_root(u, true);
        } else {
            show_entries(u, groups_.empty() ? std::string() : groups_[0]);
        }
    });
    d->add_button(tr("Cancel"));
    ui.show_dialog(std::move(d));
}

}  // namespace vplayer
