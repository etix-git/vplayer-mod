// SPDX-License-Identifier: GPL-3.0-or-later
#include "pages.hpp"

#include <sys/stat.h>

#include "images.hpp"
#include "kit_compat/cell_refresh.hpp"
#include "kit_compat/image_kinds.hpp"
#include "library.hpp"
#include "thumbnails.hpp"
#include "tr.hpp"

#include "wnk/log.hpp"
#include "wnk/platform/process.hpp"

#include <algorithm>
#include <ctime>
#include <utility>

namespace vplayer {

using namespace wnk::ui;
using wnk::Size;
namespace platform = wnk::platform;
namespace input = wnk::input;
using vplayer::ui::Chip;
using vplayer::ui::HeroCard;
using vplayer::ui::Tile;
using vplayer::ui::TileSpec;
namespace col = vplayer::ui::col;
namespace metric = vplayer::ui::metric;

namespace {

constexpr const char *kCat = "vplayer";
constexpr float kPollSeconds = 2;

// LG mounts drives with its own drivers ("tfat", "texfat", "tntfs"); people know them without the t.
std::string fs_label(const std::string &fs) {
    std::string s = fs;
    if (s == "tfat" || s == "texfat" || s == "tntfs") s = s.substr(1);
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string volume_detail(const platform::RemovableVolume &v) {
    std::string d;
    if (v.total_bytes > 0) {
        d = tr("{free} free of {total}",
               {{"free", format_bytes(v.free_bytes)}, {"total", format_bytes(v.total_bytes)}});
    }
    const std::string fs = fs_label(v.fs_type);
    if (!fs.empty() && fs != "FOLDER") d += (d.empty() ? "" : " · ") + fs;
    return d.empty() ? tr("Removable drive") : d;
}

std::string base_name(const std::string &path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string parent_of(const std::string &path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos || slash == 0 ? std::string("/") : path.substr(0, slash);
}

// A picture larger than this shows its icon on its tile, not itself.
constexpr uint64_t kTilePictureMaxBytes = 8u << 20;

TileSpec entry_tile(const platform::FileEntry &e, Thumbnails *thumbs = nullptr) {
    TileSpec t;
    if (const std::string kind = disc_folder_kind(e.path); !kind.empty()) {  // a disc folder (first)
        t.title = e.name;
        t.icon_url = ui::icon("disc");
        t.tint = ui::tint_for(e.name);
        t.badge = kind;
        t.subtitle = kind == "DVD" ? tr("Play this DVD folder") : tr("Play this Blu-ray folder");
        return t;
    }
    if (is_disc(e)) {
        t.title = display_name(e.name);
        t.icon_url = ui::icon("disc");
        t.tint = ui::tint_for(e.name);
        t.badge = extension_upper(e.name);
        t.subtitle = tr("Disc image · {size}", {{"size", format_bytes(e.size)}});
        t.meta = date_text(e.modified_s, static_cast<int64_t>(std::time(nullptr)));
        return t;
    }
    t.title = e.kind == platform::FileKind::Folder ? e.name : display_name(e.name);
    const std::string size = format_bytes(e.size);
    // The list view's right-hand column: the date (and the size where the line under the title
    // does not give it: subtitles, playlists).
    const std::string date = date_text(e.modified_s, static_cast<int64_t>(std::time(nullptr)));
    if (e.kind == platform::FileKind::Subtitle || e.kind == platform::FileKind::Playlist) {
        t.meta = date.empty() ? size : date + " · " + size;
    } else {
        t.meta = date;
    }
    switch (e.kind) {
        case platform::FileKind::Folder:
            t.icon_url = ui::icon("folder");
            t.subtitle = tr("Folder");
            break;
        case platform::FileKind::Video:
            if (thumbs != nullptr) t.image_url = thumbs->get(e);
            t.icon_url = ui::icon("film");
            t.tint = ui::tint_for(e.name);
            t.badge = extension_upper(e.name);
            t.subtitle = tr("Video · {size}", {{"size", size}});
            break;
        case platform::FileKind::Audio:
            t.icon_url = ui::icon("music");
            t.tint = ui::tint_for(e.name);
            t.badge = extension_upper(e.name);
            t.subtitle = tr("Audio · {size}", {{"size", size}});
            break;
        case platform::FileKind::Subtitle:
            t.icon_url = ui::icon("subtitle");
            t.subtitle = tr("Subtitles · {format}", {{"format", extension_upper(e.name)}});
            break;
        case platform::FileKind::Playlist:
            t.icon_url = ui::icon("playlist");
            t.subtitle = tr("Playlist · {format}", {{"format", extension_upper(e.name)}});
            break;
        case platform::FileKind::Image:
            // The picture itself where the kit reads it as it is (it decodes at the tile's size); the
            // icon for the formats libVLC makes and for files too big to decode for a tile.
            if (!vlc_image(e.name) && e.size > 0 && e.size <= kTilePictureMaxBytes) t.image_url = "file://" + e.path;
            t.icon_url = ui::icon("image");
            t.tint = ui::tint_for(e.name);
            t.badge = extension_upper(e.name);
            t.subtitle = tr("Picture · {size}", {{"size", size}});
            break;
        default:
            t.icon_url = ui::icon("file");
            t.subtitle = size;
            break;
    }
    return t;
}

Label &section_title(View &parent, const std::string &text) {
    auto &l = parent.add<Label>(text);
    l.set_font_size(30);
    l.set_bold(true);
    return l;
}

}  // namespace

void log_unshared(const std::vector<platform::RemovableVolume> &unshared) {
    static bool first = true;
    static std::vector<platform::RemovableVolume> logged;
    if (!first && same_volumes(unshared, logged)) return;
    if (first && platform::kIsWebOS) {
        bool readable = false;
        tv_mount_line({}, &readable);
        WNK_LOGI(kCat, "TV mount table (/proc/1/mounts) %s", readable ? "readable" : "not readable: using /tmp/usb folders");
    }
    first = false;
    logged = unshared;
    for (const auto &v : unshared) {
        const std::string line = tv_mount_line(v.path);
        WNK_LOGI(kCat, "not shared with the app by the TV: %s (%s)", v.path.c_str(),
                 line.empty() ? "folder under /tmp/usb" : line.c_str());
    }
}

// ==== HomePage =======================================================================================

HomePage::HomePage(Services &services) : s_(services) {
    name = "page.video";
    auto &col = add<Column>(36);

    auto &heroes = col.add<Row>(32);
    heroes.set_height(Dim::fixed(400));
    hero_ = &heroes.add<HeroCard>(ui::icon("usb"), tr("GET STARTED"), tr("Plug in a USB drive"),
                                  tr("Or open a share on your network."), ui::tint_for("hero"),
                                  [this](Ui &) {
                                      if (!volumes_.empty()) {
                                          s_.browse_to(volumes_.front().path);
                                      } else {
                                          s_.show_tab(Tab::Browse);
                                      }
                                  });
    hero_->set_width(Dim::fixed(920));
    hero_->name = "home.hero";

    auto &side = heroes.add<Column>(32);
    side.set_width(Dim::fill());
    auto &net = side.add<HeroCard>(ui::icon("server"), tr("NETWORK"), tr("Network shares"),
                                   tr("SMB, NFS, SFTP, FTP and DLNA"),
                                   ui::Color::hex(0x3B2F45FF), [this](Ui &) { s_.show_tab(Tab::Network); }, 30);
    net.set_height(Dim::fill());
    net.name = "home.network";
    auto &stream = side.add<HeroCard>(ui::icon("link"), tr("STREAM"), tr("Open a stream"),
                                      tr("HTTP, HLS, RTSP and IPTV lists"),
                                      ui::Color::hex(0x2F4538FF),
                                      [this](Ui &) { s_.open_stream(); }, 30);
    stream.set_height(Dim::fill());
    stream.name = "home.stream";

    auto &header = col.add<Row>(16);
    header.set_align(Align::Stretch, Align::Start);
    rail_tabs_ = &header.add<ui::PillTabs>(std::vector<std::string>{tr("Continue watching"), tr("Recently added")},
                                           [this](Ui &u, int i) {
                                               rail_mode_ = i;
                                               show_rail(u);
                                           });
    rail_tabs_->set_selected(1);
    rail_tabs_->tab(0).set_visible(false);  // until something can be continued
    rail_tabs_->set_align(Align::Start, Align::End);
    recent_source_ = &header.add<Label>("");
    recent_source_->set_font_size(20);
    recent_source_->set_muted(true);
    recent_source_->set_align(Align::Start, Align::End);

    auto &rail_box = col.add<View>();
    rail_box.set_height(Dim::fixed(metric::tile_h + 34));
    rail_ = &rail_box.add<CollectionView>(Axis::Horizontal, 1, Size{metric::tile_w, metric::tile_h}, metric::tile_gap);
    rail_->set_content_padding(Insets{12, 20, 12, 12});
    rail_->name = "home.recent";
    rail_->on_activate = [this](Ui &, size_t i) {
        if (rail_mode_ == 0) {
            if (i >= continue_.size()) return;
            platform::FileEntry e;
            e.name = continue_[i].name;
            e.path = continue_[i].path;
            e.kind = platform::file_kind(e.name) == platform::FileKind::Audio ? platform::FileKind::Audio
                                                                              : platform::FileKind::Video;
            s_.play(e);
            return;
        }
        if (i < recent_.size()) s_.play(recent_[i]);
    };
    recent_empty_ = &rail_box.add<Label>("");
    recent_empty_->set_font_size(22);
    recent_empty_->set_muted(true);
    recent_empty_->set_align(Align::Start, Align::Center);
    recent_empty_->set_padding(Insets{12, 0, 0, 0});
}

void HomePage::update(Ui &ui, float dt) {
    Page::update(ui, dt);
    if (s_.thumbnails != nullptr && s_.thumbnails->generation() != thumbs_gen_) {  // new thumbnails
        thumbs_gen_ = s_.thumbnails->generation();
        // Into the tiles on screen, in place (KIT-GAP(cell-refresh)): show_rail would make every tile
        // again, and each would blink. Tiles made later take theirs from the factory.
        compat::for_each_live_cell(*rail_, [this](size_t i, View &cell) {
            if (const std::string url = rail_thumbnail(i); !url.empty()) ui::set_thumbnail(&cell, url);
        });
    }
    // Resume points changed (a file was played): the "Continue watching" list follows.
    if (s_.history != nullptr && s_.history->loaded() && s_.history->generation() != history_gen_) {
        history_gen_ = s_.history->generation();
        continue_ = s_.history->continue_list(20);
        rail_tabs_->tab(0).set_visible(!continue_.empty());
        if (!continue_.empty() && !continue_shown_) {  // once: do not move the rail under the viewer later
            continue_shown_ = true;
            rail_mode_ = 0;
            rail_tabs_->set_selected(0);
        }
        if (continue_.empty() && rail_mode_ == 0) {
            rail_mode_ = 1;
            rail_tabs_->set_selected(1);
        }
        show_rail(ui);
    }
    poll_ += dt;
    if (first_ || poll_ >= kPollSeconds) {
        refresh_volumes(ui, first_);
        first_ = false;
        poll_ = 0;
    }
}

void HomePage::refresh_volumes(Ui &ui, bool force) {
    auto vols = media_volumes();
    auto unshared = unshared_volumes(tv_volumes(), vols);
    log_unshared(unshared);
    const bool drives_changed = force || !same_volumes(vols, volumes_);
    if (!drives_changed && same_volumes(unshared, unshared_)) return;
    volumes_ = std::move(vols);
    unshared_ = std::move(unshared);

    if (volumes_.empty() && !unshared_.empty()) {
        // Connected, but the TV kept them out of the app's jail (docs/USB-DRIVES.md).
        const std::string what =
            unshared_.size() == 1
                ? tr("But the TV did not share it with apps.")
                : tr("{drives}: the TV did not share them with apps.", {{"drives", unshared_names(unshared_)}});
        hero_->set_texts(tr("USB DRIVE"), unshared_title(unshared_), what + " " + unshared_hint(unshared_));
    } else if (volumes_.empty()) {
        hero_->set_texts(tr("GET STARTED"), tr("Plug in a USB drive"),
                         tr("Or open a share on your network. Videos, music and playlists in almost any format."));
    } else {
        const auto &v = volumes_.front();
        std::string detail = volume_detail(v);
        if (volumes_.size() > 1)
            detail += " · " + trn("{n} more", "{n} more", static_cast<int64_t>(volumes_.size()) - 1);
        if (!unshared_.empty()) {
            detail += " · " + trn("{n} not shared by the TV", "{n} not shared by the TV",
                                  static_cast<int64_t>(unshared_.size()));
        }
        const std::string kind = v.fs_type == "folder" ? tr("FOLDER")
                                 : is_disc_volume(v)     ? tr("CD/DVD DRIVE")
                                                         : tr("USB DRIVE");
        hero_->set_texts(kind, v.name, detail);
    }
    if (!drives_changed) {  // only the note changed: the newest videos stay as they are
        if (volumes_.empty()) recent_empty_->set_text(no_drive_text());
        return;
    }
    recent_empty_->set_text(volumes_.empty() ? no_drive_text() : tr("Looking for videos…"));
    recent_empty_->set_visible(true);
    (void)ui;

    auto vols_copy = volumes_;
    wnk::async::run_then_post<std::vector<platform::FileEntry>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [vols_copy](const wnk::async::CancellationToken &) { return recent_videos(vols_copy, 20); },
        [this](std::vector<platform::FileEntry> files) { show_recent(s_.ctx->ui(), std::move(files)); });
}

std::string HomePage::no_drive_text() const {
    if (!unshared_.empty()) return unshared_text(unshared_) + ".";
    return tr("Plug in a USB drive to see its newest videos here.");
}

void HomePage::show_recent(Ui &ui, std::vector<platform::FileEntry> files) {
    recent_ = std::move(files);
    recent_loaded_ = true;
    show_rail(ui);
    WNK_LOGI(kCat, "home ready: %zu drives, %zu recent videos", volumes_.size(), recent_.size());
}

void HomePage::show_rail(Ui &) {
    if (rail_mode_ == 0) {
        rail_->set_items(continue_.size(), [this](Ui &, size_t i) -> std::unique_ptr<View> {
            const auto &h = continue_[i];
            TileSpec t;
            t.title = display_name(h.name);
            t.icon_url = ui::icon(platform::file_kind(h.name) == platform::FileKind::Audio ? "music" : "film");
            t.tint = ui::tint_for(h.name);
            t.badge = extension_upper(h.name);
            const bool remote = h.path.find("://") != std::string::npos;
            t.image_url = rail_thumbnail(i);
            t.subtitle = remote ? tr("From {time} · network", {{"time", clock_text(h.position_ms)}})
                                : tr("From {time}", {{"time", clock_text(h.position_ms)}});
            if (h.length_ms > h.position_ms) {
                t.corner = trn("{n} min left", "{n} min left", (h.length_ms - h.position_ms + 59'999) / 60'000);
                t.progress = static_cast<float>(h.position_ms) / static_cast<float>(h.length_ms);
            }
            return std::make_unique<Tile>(t);
        });
        recent_source_->set_text(tr("Where you stopped"));
        recent_empty_->set_visible(false);
        return;
    }
    rail_->set_items(recent_.size(), [this](Ui &, size_t i) -> std::unique_ptr<View> {
        const auto &e = recent_[i];
        TileSpec t = entry_tile(e, s_.thumbnails);
        t.subtitle = base_name(parent_of(e.path)) + " · " + format_bytes(e.size);
        return std::make_unique<Tile>(t);
    });
    recent_source_->set_text(recent_.empty() ? std::string() : tr("Newest videos on your drives"));
    recent_empty_->set_visible(recent_.empty() && recent_loaded_);
    if (recent_.empty()) {
        recent_empty_->set_text(volumes_.empty() ? no_drive_text() : tr("No videos found on the connected drives."));
    }
}

std::string HomePage::rail_thumbnail(size_t i) {
    if (s_.thumbnails == nullptr) return {};
    if (rail_mode_ != 0) return i < recent_.size() ? s_.thumbnails->get(recent_[i]) : std::string();
    if (i >= continue_.size()) return {};
    // A local video's thumbnail (the cache knows a file by its path, size and date).
    const auto &h = continue_[i];
    struct stat st {};
    if (h.path.find("://") != std::string::npos || platform::file_kind(h.name) != platform::FileKind::Video ||
        ::stat(h.path.c_str(), &st) != 0)
        return {};
    platform::FileEntry e;
    e.name = h.name;
    e.path = h.path;
    e.kind = platform::FileKind::Video;
    e.size = static_cast<uint64_t>(st.st_size);
    e.modified_s = static_cast<int64_t>(st.st_mtime);
    return s_.thumbnails->get(e);
}

// ==== BrowsePage =====================================================================================

BrowsePage::BrowsePage(Services &services) : s_(services) {
    name = "page.browse";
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
    view_ctl_ = &header.add<ui::ViewControls>("browse", [this](Ui &u, bool, SortMode) {
        view_touched_ = true;
        store_view_prefs(s_, "browse", view_ctl_->list(), view_ctl_->sort());
        apply_view(u);
    });
    const ViewPrefs prefs = view_prefs(s_, "browse");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));

    auto &body = col.add<View>();
    body.set_height(Dim::fill());
    items_ = &body.add<ui::ItemsView>("browse");
    items_->on_activate = [this](Ui &ui, size_t i) { activate(ui, i); };
    message_ = &body.add<Label>("");
    message_->set_font_size(24);
    message_->set_muted(true);
    message_->set_max_lines(3);
    message_->set_text_align(Align::Center);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);
}

void BrowsePage::apply_view_prefs(Ui &ui) {
    if (view_touched_) return;
    const ViewPrefs prefs = view_prefs(s_, "browse");
    view_ctl_->set_state(prefs.list, static_cast<SortMode>(prefs.sort));
    apply_view(ui);
}

void BrowsePage::show_items() {
    if (folder_.empty()) {
        items_->set_specs(volumes_.size(), [this](size_t i) {
            const auto &v = volumes_[i];
            TileSpec t;
            t.title = v.name;
            t.subtitle = volume_detail(v);
            t.icon_url = ui::icon(is_disc_volume(v) ? "disc" : "usb");
            return t;
        });
        return;
    }
    items_->set_specs(entries_.size(), [this](size_t i) { return entry_tile(entries_[i], s_.thumbnails); });
}

void BrowsePage::sort_listing() {
    sorted_ = view_ctl_->effective_sort();
    // A disc folder's disc (inserted first) stays first.
    const bool disc = !entries_.empty() && !disc_folder_kind(entries_.front().path).empty();
    std::vector<platform::FileEntry> rest(entries_.begin() + (disc ? 1 : 0), entries_.end());
    sort_files(&rest, sorted_);
    std::copy(rest.begin(), rest.end(), entries_.begin() + (disc ? 1 : 0));
}

void BrowsePage::apply_view(Ui &ui) {
    items_->set_list(ui, view_ctl_->list());
    if (folder_.empty() || entries_.empty() || view_ctl_->effective_sort() == sorted_) return;
    // Re-sorted: the same entry keeps the focus.
    const bool had = ui.has_focus_within(items_);
    const size_t at = items_->focused_index();
    const std::string path = at < entries_.size() ? entries_[at].path : std::string();
    sort_listing();
    show_items();
    if (!had) return;
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].path == path) items_->focus_index(ui, i);
}

void BrowsePage::on_shown(Ui &ui) {
    if (!started_ || folder_.empty()) {
        started_ = true;
        show_volumes(ui);
    }
}

void BrowsePage::update(Ui &ui, float dt) {
    Page::update(ui, dt);
    if (s_.thumbnails != nullptr && s_.thumbnails->generation() != thumbs_gen_) {  // new thumbnails
        thumbs_gen_ = s_.thumbnails->generation();
        // In place, as on Home (KIT-GAP(cell-refresh)); the drives' list has none.
        if (!folder_.empty()) {
            compat::for_each_live_cell(items_->collection(), [this](size_t i, View &cell) {
                if (i >= entries_.size()) return;
                if (const std::string url = s_.thumbnails->get(entries_[i]); !url.empty()) ui::set_thumbnail(&cell, url);
            });
        }
    }
    poll_ += dt;
    if (poll_ < kPollSeconds) return;
    poll_ = 0;
    auto vols = media_volumes();
    auto unshared = unshared_volumes(tv_volumes(), vols);
    log_unshared(unshared);
    if (same_volumes(vols, volumes_) && same_volumes(unshared, unshared_)) return;
    unshared_ = std::move(unshared);
    if (folder_.empty()) {
        show_volumes(ui);
    } else {
        volumes_ = std::move(vols);
        if (volume_of(folder_) == nullptr) {
            ui.toast(tr("The drive was removed."));
            open(ui, "");
        }
    }
}

const platform::RemovableVolume *BrowsePage::volume_of(const std::string &path) const {
    const platform::RemovableVolume *best = nullptr;
    for (const auto &v : volumes_) {
        if (path.compare(0, v.path.size(), v.path) != 0) continue;
        if (path.size() != v.path.size() && path[v.path.size()] != '/') continue;
        if (best == nullptr || v.path.size() > best->path.size()) best = &v;
    }
    return best;
}

void BrowsePage::set_crumbs(const std::string &folder) {
    crumbs_->clear_children();
    auto chevron = [this] {
        auto &c = crumbs_->add<ImageView>(ui::icon("chevron-right"));
        c.set_size(22, 22);
        c.set_fit(ImageFit::Contain);
        c.set_align(Align::Start, Align::Center);
    };
    auto crumb = [this](const std::string &text, bool last) {
        auto &c = crumbs_->add<Chip>(text, last ? col::crumb : col::surface, 21, last);
        c.set_color(last ? col::text : col::text_soft);
        c.set_align(Align::Start, Align::Center);
    };
    const auto *vol = volume_of(folder);
    crumb(tr("USB drives"), folder.empty() || vol == nullptr);
    if (folder.empty() || vol == nullptr) return;
    std::vector<std::string> parts{vol->name};
    std::string rest = folder.substr(vol->path.size());
    size_t start = 0;
    while (start < rest.size()) {
        size_t slash = rest.find('/', start);
        if (slash == std::string::npos) slash = rest.size();
        if (slash > start) parts.push_back(rest.substr(start, slash - start));
        start = slash + 1;
    }
    // Deep folders: keep the drive and the last two levels.
    if (parts.size() > 3) parts.erase(parts.begin() + 1, parts.end() - 2), parts.insert(parts.begin() + 1, "…");
    for (size_t i = 0; i < parts.size(); ++i) {
        chevron();
        crumb(parts[i], i + 1 == parts.size());
    }
}

void BrowsePage::open(Ui &ui, const std::string &folder, const std::string &focus_path, bool take_focus) {
    started_ = true;
    want_focus_ = want_focus_ || take_focus;
    listing_.cancel();
    listing_ = wnk::async::CancellationSource();
    if (folder.empty()) {
        show_volumes(ui, focus_path);
        return;
    }
    if (volumes_.empty()) volumes_ = media_volumes();
    folder_ = folder;
    set_crumbs(folder_);
    count_->set_text(tr("Loading…"));
    wnk::async::run_then_post<std::pair<std::vector<platform::FileEntry>, std::string>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), listing_.token(),
        [folder](const wnk::async::CancellationToken &) {
            std::pair<std::vector<platform::FileEntry>, std::string> r;
            platform::list_folder(folder, &r.first, &r.second);
            for (auto &e : r.first) compat::fix_kind(e);  // KIT-GAP(image-ext): TIFF, PSD... as pictures
            return r;
        },
        [this, focus_path](std::pair<std::vector<platform::FileEntry>, std::string> r) {
            show_entries(s_.ctx->ui(), std::move(r.first), r.second, focus_path);
        });
}

void BrowsePage::show_volumes(Ui &ui, const std::string &focus_path) {
    folder_.clear();
    entries_.clear();
    volumes_ = media_volumes();
    unshared_ = unshared_volumes(tv_volumes(), volumes_);
    log_unshared(unshared_);
    set_crumbs("");
    std::string count = trn("{n} drive", "{n} drives", static_cast<int64_t>(volumes_.size()));
    if (!unshared_.empty()) {
        count += " · " + trn("{n} not shared by the TV", "{n} not shared by the TV",
                             static_cast<int64_t>(unshared_.size()));
    }
    count_->set_text(count);
    view_ctl_->set_dates_available(false);  // drives are not sorted by date
    show_items();
    if (!unshared_.empty()) {
        // Connected, but the TV kept them out of the app's jail (docs/USB-DRIVES.md).
        message_->set_text(unshared_text(unshared_) + ".\n" + unshared_hint(unshared_));
    } else {
        message_->set_text(tr("No USB drive is connected.\nPlug one into the TV and it shows up here."));
    }
    message_->set_visible(volumes_.empty());
    place_focus(ui, focus_path);
}

void BrowsePage::show_entries(Ui &ui, std::vector<platform::FileEntry> entries, const std::string &error,
                              const std::string &focus_path) {
    entries_ = std::move(entries);
    view_ctl_->set_dates_available(has_dates(entries_));
    sort_listing();
    // A DVD or Blu-ray folder (VIDEO_TS or BDMV inside): the disc first, played as one.
    if (const std::string mrl = disc_folder_mrl(folder_, entries_); !mrl.empty()) {
        platform::FileEntry disc;
        disc.name = base_name(folder_);
        disc.path = mrl;
        disc.kind = platform::FileKind::Video;
        entries_.insert(entries_.begin(), std::move(disc));
    }
    const size_t n = entries_.size();
    count_->set_text(trn("{n} item", "{n} items", static_cast<int64_t>(n)));
    show_items();
    if (!error.empty()) {
        message_->set_text(tr("This folder cannot be read.") + "\n" + error);
    } else {
        message_->set_text(tr("This folder is empty."));
    }
    message_->set_visible(n == 0);
    place_focus(ui, focus_path);
    WNK_LOGI(kCat, "browse %s: %zu entries%s%s", folder_.c_str(), n, error.empty() ? "" : ", error: ",
             error.c_str());
}

void BrowsePage::place_focus(Ui &ui, const std::string &focus_path) {
    if (items_->count() == 0) return;
    if (!want_focus_ && !ui.has_focus_within(this)) return;
    want_focus_ = false;
    size_t index = 0;
    if (!focus_path.empty()) {
        if (folder_.empty()) {
            for (size_t i = 0; i < volumes_.size(); ++i)
                if (volumes_[i].path == focus_path) index = i;
        } else {
            for (size_t i = 0; i < entries_.size(); ++i)
                if (entries_[i].path == focus_path) index = i;
        }
    }
    items_->focus_index(ui, index);
}

void BrowsePage::activate(Ui &ui, size_t i) {
    if (folder_.empty()) {
        if (i < volumes_.size()) open(ui, volumes_[i].path, {}, true);
        return;
    }
    if (i >= entries_.size()) return;
    const auto e = entries_[i];
    switch (e.kind) {
        case platform::FileKind::Folder: open(ui, e.path, {}, true); break;
        case platform::FileKind::Video:
        case platform::FileKind::Audio:
        case platform::FileKind::Playlist: s_.play(e); break;
        case platform::FileKind::Subtitle:
            ui.toast(tr("Subtitle files are used automatically when the video next to them plays."));
            break;
        case platform::FileKind::Image: {
            // The folder's pictures, in the order shown, for left/right.
            std::vector<platform::FileEntry> pictures;
            size_t at = 0;
            for (const auto &x : entries_) {
                if (x.kind != platform::FileKind::Image) continue;
                if (x.path == e.path) at = pictures.size();
                pictures.push_back(x);
            }
            if (s_.view_images) s_.view_images(std::move(pictures), at);
            break;
        }
        default:
            if (is_disc(e)) {
                s_.play(e);
            } else {
                ui.toast(tr("Pylon cannot open this kind of file yet."));
            }
            break;
    }
}

bool BrowsePage::on_action(Ui &ui, const input::ActionEvent &e) {
    if (view_ctl_->handle_key(ui, e)) return true;  // Green: grid or list; Yellow: the sort
    if (e.action != input::Action::Back || folder_.empty()) return Page::on_action(ui, e);
    if (e.phase != input::Phase::Press) return true;
    const auto *vol = volume_of(folder_);
    if (vol == nullptr || folder_ == vol->path) {
        open(ui, "", vol ? vol->path : std::string(), true);
    } else {
        open(ui, parent_of(folder_), folder_, true);
    }
    return true;
}

// ==== PlaceholderPage ================================================================================

PlaceholderPage::PlaceholderPage(const std::string &icon_url, const std::string &title, const std::string &body) {
    auto &col = add<Column>(20);
    col.set_align(Align::Center, Align::Center);
    auto &img = col.add<ImageView>(icon_url);
    img.set_size(96, 96);
    img.set_fit(ImageFit::Contain);
    img.set_align(Align::Center, Align::Start);
    auto &t = col.add<Label>(title);
    t.set_font_size(36);
    t.set_bold(true);
    t.set_align(Align::Center, Align::Start);
    auto &b = col.add<Label>(body);
    b.set_font_size(22);
    b.set_muted(true);
    b.set_max_lines(3);
    b.set_text_align(Align::Center);
    b.set_width(Dim::fixed(900));
    b.set_align(Align::Center, Align::Start);
}

}  // namespace vplayer
