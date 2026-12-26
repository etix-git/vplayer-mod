// SPDX-License-Identifier: GPL-3.0-or-later
#include "pages.hpp"

#include <sys/stat.h>

#include "ui/dialogs.hpp"
#include "images.hpp"
#include "kit_compat/cell_refresh.hpp"
#include "kit_compat/image_kinds.hpp"
#include "library.hpp"
#include "thumbnails.hpp"
#include "tr.hpp"

#include "wnk/log.hpp"
#include "wnk/platform/process.hpp"
#include "wnk/ui/navigation.hpp"

#include <algorithm>
#include <ctime>
#include <random>
#include <utility>

namespace vplayer {

using namespace wnk::ui;
using wnk::Size;
namespace platform = wnk::platform;
namespace input = wnk::input;
using vplayer::ui::Chip;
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

}  // namespace

// What the history says of a video: watched, or how far it got (the tile's chip or bar).
void mark_played(TileSpec *t, const HistoryEntry *h) {
    if (h == nullptr) return;
    if (h->watched) {
        t->watched = true;
    } else if (h->position_ms > 0 && h->length_ms > 0) {
        t->progress = static_cast<float>(h->position_ms) / static_cast<float>(h->length_ms);
    }
}

const HistoryEntry *history_of(const PlayHistory *history, const std::string &path) {
    if (history == nullptr) return nullptr;
    for (const auto &h : history->entries())
        if (h.path == path) return &h;
    return nullptr;
}

TileSpec entry_tile(const platform::FileEntry &e, Thumbnails *thumbs) {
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

namespace {

constexpr float kFeatureH = 420, kFeaturePicW = 746, kSourceH = 168;

// A resume point as a tile: its thumbnail where one is cached, how far it got.
TileSpec continue_tile(const HistoryEntry &h, Thumbnails *thumbs) {
    TileSpec t;
    t.title = display_name(h.name);
    t.icon_url = ui::icon(platform::file_kind(h.name) == platform::FileKind::Audio ? "music" : "film");
    t.tint = ui::tint_for(h.name);
    t.badge = extension_upper(h.name);
    const bool remote = h.path.find("://") != std::string::npos;
    // A local video's thumbnail (the cache knows a file by its path, size and date).
    struct stat st {};
    if (!remote && thumbs != nullptr && platform::file_kind(h.name) == platform::FileKind::Video &&
        ::stat(h.path.c_str(), &st) == 0) {
        platform::FileEntry e;
        e.name = h.name;
        e.path = h.path;
        e.kind = platform::FileKind::Video;
        e.size = static_cast<uint64_t>(st.st_size);
        e.modified_s = static_cast<int64_t>(st.st_mtime);
        t.image_url = thumbs->get(e);
    }
    t.subtitle = remote ? tr("From {time} · network", {{"time", clock_text(h.position_ms)}})
                        : tr("From {time}", {{"time", clock_text(h.position_ms)}});
    if (h.length_ms > h.position_ms) {
        t.corner = trn("{n} min left", "{n} min left", (h.length_ms - h.position_ms + 59'999) / 60'000);
        t.progress = static_cast<float>(h.position_ms) / static_cast<float>(h.length_ms);
    }
    return t;
}

Label &heading(View &parent, const std::string &text, float size = 36) {
    auto &l = parent.add<Label>(text);
    l.set_font_size(size);
    l.set_bold(true);
    l.set_color(col::text);
    return l;
}

// Home's scrolling. A view that shows without scrolling brings the page back to its top: the title
// and the feature's picture above the first buttons take no focus, so the focus alone never reaches them.
class HomeScroll final : public ScrollView {
 protected:
    void on_descendant_focused(Ui &ui, View *child, View *focused) override {
        if (ui.focus_source() != FocusSource::Pointer && focused->frame().bottom() <= content_rect().bottom())
            scroll_to(0);
        else
            ScrollView::on_descendant_focused(ui, child, focused);
    }
};

}  // namespace

HomePage::HomePage(Services &services) : s_(services) {
    name = "page.video";
    auto &scroll = add<HomeScroll>();
    scroll.set_width(Dim::fill());
    scroll.set_height(Dim::fill());
    scroll.margin = 96;
    auto &col = scroll.add<Column>(36);
    col.set_width(Dim::fill());
    col.set_padding(Insets{0, 0, 0, 64});

    auto &title = heading(col, tr("Home"), 52);
    title.set_height(Dim::fixed(vplayer::ui::metric::top_bar_h));

    // ---- the feature: what to continue (hidden while there is nothing: the sources come first) ----
    auto &feature = col.add<View>();
    feature_ = &feature;
    feature.set_height(Dim::fixed(kFeatureH));
    feature.set_visible(false);

    resume_ = &feature.add<Row>(0);
    resume_->set_width(Dim::fill());
    resume_->set_height(Dim::fill());
    resume_->set_background(col::surface, 32);
    resume_->name = "home.resume";
    resume_pic_ = &resume_->add<View>();
    resume_pic_->set_width(Dim::fixed(kFeaturePicW));
    resume_pic_->set_height(Dim::fill());
    resume_pic_->set_background(ui::tint_for("hero"), 32);
    resume_img_ = &resume_pic_->add<ImageView>("");
    resume_img_->set_fit(ImageFit::Cover);
    resume_img_->set_width(Dim::fill());
    resume_img_->set_height(Dim::fill());
    resume_icon_ = &resume_pic_->add<ImageView>(ui::icon("film"));
    resume_icon_->set_fit(ImageFit::Contain);
    resume_icon_->set_size(120, 120);
    resume_icon_->set_align(Align::Center, Align::Center);

    auto &info = resume_->add<Column>(18);
    info.set_width(Dim::fill());
    info.set_padding(Insets{52, 48, 48, 48});
    auto &kicker = info.add<Label>(tr("CONTINUE WATCHING"));
    kicker.set_font_size(24);
    kicker.set_bold(true);
    kicker.set_color(col::accent);
    resume_title_ = &info.add<Label>("");
    resume_title_->set_font_size(46);
    resume_title_->set_bold(true);
    resume_title_->set_max_lines(2);
    resume_detail_ = &info.add<Label>("");
    resume_detail_->set_font_size(27);
    resume_detail_->set_color(col::text_soft);
    auto &track = info.add<Row>(0);
    track.set_width(Dim::fill());
    track.set_height(Dim::fixed(12));
    track.set_background(col::raised, 6);
    resume_bar_ = &track.add<View>();
    resume_bar_->set_height(Dim::fill());
    resume_bar_->set_background(col::accent, 6);
    resume_rest_ = &track.add<View>();
    info.add<View>().set_height(Dim::fill());
    auto &buttons = info.add<Row>(20);
    buttons.add<ui::PillButton>("play", tr("Resume"), [this](Ui &) { play_continue(0, false); }).name = "home.resume.play";
    buttons.add<ui::PillButton>("restart", tr("Start over"), [this](Ui &) { play_continue(0, true); }).name =
        "home.resume.restart";
    resume_->set_visible(false);  // until there is something to continue


    // ---- sources ----
    heading(col, tr("Sources"));
    auto &sources = col.add<Row>(28);
    sources.set_height(Dim::fixed(kSourceH));
    usb_ = &sources.add<ui::SourceCard>(ui::icon("usb"), tr("USB drive"), tr("Plug one in to play from it"), [this](Ui &) {
        if (!volumes_.empty()) {
            s_.browse_to(volumes_.front().path);
        } else {
            s_.show_tab(Tab::Browse);
        }
    });
    usb_->name = "home.usb";
    auto &net = sources.add<ui::SourceCard>(ui::icon("server"), tr("Network shares"), tr("SMB, NFS, SFTP, FTP and DLNA"),
                                            [this](Ui &) { s_.show_tab(Tab::Network); });
    net.name = "home.network";
    auto &stream = sources.add<ui::SourceCard>(ui::icon("link"), tr("Open a stream"), tr("HTTP, HLS, RTSP and IPTV lists"),
                                               [this](Ui &) { s_.open_stream(); });
    stream.name = "home.stream";
    for (auto *c : {static_cast<View *>(usb_), static_cast<View *>(&net), static_cast<View *>(&stream)}) {
        c->set_width(Dim::fill());
        c->set_height(Dim::fill());
    }

    // ---- the newest videos ----
    auto &header = col.add<Row>(20);
    heading(header, tr("Recently added")).set_align(Align::Start, Align::End);
    recent_source_ = &header.add<Label>("");
    recent_source_->set_font_size(24);
    recent_source_->set_color(col::muted);
    recent_source_->set_align(Align::Start, Align::End);

    auto &rail_box = col.add<View>();
    rail_box.set_height(Dim::fixed(metric::tile_h + 34));
    rail_ = &rail_box.add<CollectionView>(Axis::Horizontal, 1, Size{metric::tile_w, metric::tile_h}, metric::tile_gap);
    rail_->set_content_padding(Insets{12, 20, 12, 12});
    rail_->name = "home.recent";
    rail_->on_activate = [this](Ui &, size_t i) {
        if (i < recent_.size()) s_.play(recent_[i]);
    };
    recent_empty_ = &rail_box.add<Label>("");
    recent_empty_->set_font_size(26);
    recent_empty_->set_color(col::muted);
    recent_empty_->set_align(Align::Start, Align::Center);
    recent_empty_->set_padding(Insets{12, 0, 0, 0});

    // ---- the rest of what can be continued ----
    more_title_ = &heading(col, tr("Also in progress"));
    more_box_ = &col.add<View>();
    more_box_->set_height(Dim::fixed(metric::tile_h + 34));
    more_ = &more_box_->add<CollectionView>(Axis::Horizontal, 1, Size{metric::tile_w, metric::tile_h}, metric::tile_gap);
    more_->set_content_padding(Insets{12, 20, 12, 12});
    more_->name = "home.continue";
    more_->on_activate = [this](Ui &, size_t i) { play_continue(i + 1, false); };
    more_title_->set_visible(false);
    more_box_->set_visible(false);
}

void HomePage::play_continue(size_t index, bool from_start) {
    if (index >= continue_.size()) return;
    const HistoryEntry h = continue_[index];
    if (from_start && s_.history != nullptr) s_.history->restart(h.path, s_.ctx->pool());
    platform::FileEntry e;
    e.name = h.name;
    e.path = h.path;
    e.kind = platform::file_kind(e.name) == platform::FileKind::Audio ? platform::FileKind::Audio : platform::FileKind::Video;
    s_.play(e);
}

void HomePage::update(Ui &ui, float dt) {
    Page::update(ui, dt);
    // New thumbnails, or the thumbnailer just started (libVLC comes up after the page was built: the
    // tiles made before it asked for none).
    if (s_.thumbnails != nullptr && (s_.thumbnails->generation() != thumbs_gen_ || !thumbs_seen_)) {
        thumbs_seen_ = true;
        thumbs_gen_ = s_.thumbnails->generation();
        // Into the tiles on screen, in place (KIT-GAP(cell-refresh)): rebuilding the rows would make
        // every tile again, and each would blink. Tiles made later take theirs from the factory.
        compat::for_each_live_cell(*rail_, [this](size_t i, View &cell) {
            if (i >= recent_.size()) return;
            if (const std::string url = s_.thumbnails->get(recent_[i]); !url.empty()) ui::set_thumbnail(&cell, url);
        });
        compat::for_each_live_cell(*more_, [this](size_t i, View &cell) {
            if (i + 1 >= continue_.size()) return;
            const std::string url = continue_tile(continue_[i + 1], s_.thumbnails).image_url;
            if (!url.empty()) ui::set_thumbnail(&cell, url);
        });
        if (!continue_.empty()) show_resume_picture(continue_tile(continue_.front(), s_.thumbnails));
    }
    // Resume points changed (a file was played): the feature and the row follow.
    if (s_.history != nullptr && s_.history->loaded() && s_.history->generation() != history_gen_) {
        history_gen_ = s_.history->generation();
        continue_ = s_.history->continue_list(20);
        show_continue(ui);
        if (!recent_.empty()) {  // their watched marks
            const bool had = ui.has_focus_within(rail_);
            const size_t at = rail_->focused_index();
            show_recent_rail();
            if (had && !ui.pointer_active()) rail_->focus_index(ui, at);
        }
    }
    poll_ += dt;
    if (first_ || poll_ >= kPollSeconds) {
        refresh_volumes(ui, first_);
        first_ = false;
        poll_ = 0;
    }
}

void HomePage::show_continue(Ui &ui) {
    const bool any = !continue_.empty();
    // The feature going away under the focus (its last resume point gone): the sources take it.
    const bool had = ui.has_focus_within(resume_);
    const bool had_more = ui.has_focus_within(more_);
    feature_->set_visible(any);
    resume_->set_visible(any);
    if (any) {
        const TileSpec t = continue_tile(continue_.front(), s_.thumbnails);
        resume_title_->set_text(t.title);
        resume_detail_->set_text(t.corner.empty() ? t.subtitle : t.subtitle + " · " + t.corner);
        resume_pic_->set_background(t.tint, 32);
        resume_icon_->set_url(t.icon_url);
        show_resume_picture(t);
        const float p = std::clamp(t.progress < 0 ? 0.0f : t.progress, 0.001f, 0.999f);
        resume_bar_->set_width(Dim::fill(p));
        resume_rest_->set_width(Dim::fill(1 - p));
    }
    if (had && !any) ui.focus(usb_);
    // The resume points arrive after the page is shown: the first time there are some, Resume takes
    // the focus from the first source card (where it started), as if they had been there all along.
    if (any && !resume_offered_ && ui.is_focused(usb_)) ui.focus_within(resume_);
    if (any) resume_offered_ = true;

    const size_t more = continue_.size() > 1 ? continue_.size() - 1 : 0;
    more_title_->set_visible(more > 0);
    more_box_->set_visible(more > 0);
    const size_t at = more_->focused_index();
    more_->set_items(more, more == 0 ? CollectionView::Factory{} : [this](Ui &, size_t i) -> std::unique_ptr<View> {
        return std::make_unique<Tile>(continue_tile(continue_[i + 1], s_.thumbnails));
    });
    if (had_more) {
        if (more > 0) {
            more_->focus_index(ui, std::min(at, more - 1));
        } else {
            ui.focus_within(resume_);
        }
    }
}

// The feature's picture, or its icon until there is one. The same picture again changes nothing (new
// thumbnails come while it shows).
void HomePage::show_resume_picture(const TileSpec &t) {
    if (resume_img_->url() != t.image_url) resume_img_->set_url(t.image_url);
    resume_img_->set_visible(!t.image_url.empty());
    resume_icon_->set_visible(t.image_url.empty());
}

void HomePage::refresh_volumes(Ui &ui, bool force) {
    auto vols = media_volumes();
    auto unshared = unshared_volumes(tv_volumes(), vols);
    log_unshared(unshared);
    const bool drives_changed = force || !same_volumes(vols, volumes_);
    if (!drives_changed && same_volumes(unshared, unshared_)) return;
    volumes_ = std::move(vols);
    unshared_ = std::move(unshared);

    if (volumes_.empty()) {
        usb_->set_texts(unshared_.empty() ? tr("USB drive") : unshared_title(unshared_),
                        unshared_.empty() ? tr("Plug one in to play from it") : tr("Not shared with apps by the TV"));
    } else {
        // Short enough for one line on the card: the free space, and how many other drives there are.
        const auto &v = volumes_.front();
        std::string detail = v.total_bytes > 0 ? tr("{free} free", {{"free", format_bytes(v.free_bytes)}}) : tr("Removable drive");
        if (volumes_.size() > 1)
            detail += " · " + trn("{n} more", "{n} more", static_cast<int64_t>(volumes_.size()) - 1);
        usb_->set_texts(v.name, detail);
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

void HomePage::show_recent(Ui &, std::vector<platform::FileEntry> files) {
    recent_ = std::move(files);
    recent_loaded_ = true;
    show_recent_rail();
    WNK_LOGI(kCat, "home ready: %zu drives, %zu recent videos", volumes_.size(), recent_.size());
}

void HomePage::show_recent_rail() {
    rail_->set_items(recent_.size(), recent_.empty() ? CollectionView::Factory{} : [this](Ui &, size_t i) -> std::unique_ptr<View> {
        const auto &e = recent_[i];
        TileSpec t = entry_tile(e, s_.thumbnails);
        t.subtitle = base_name(parent_of(e.path)) + " · " + format_bytes(e.size);
        mark_played(&t, history_of(s_.history, e.path));
        return std::make_unique<Tile>(t);
    });
    recent_source_->set_text(recent_.empty() ? std::string() : tr("Newest videos on your drives"));
    recent_empty_->set_visible(recent_.empty() && recent_loaded_);
    if (recent_.empty()) {
        recent_empty_->set_text(volumes_.empty() ? no_drive_text() : tr("No videos found on the connected drives."));
    }
}

// ==== BrowsePage =====================================================================================

BrowsePage::BrowsePage(Services &services) : s_(services) {
    name = "page.browse";
    auto &col = add<Column>(24);

    // The folder's name as the page's title (with the way there before it), then its count and the
    // view controls on a row of their own.
    const ui::PageHeader page_header = ui::add_page_header(col);
    crumbs_ = page_header.crumbs;
    count_ = page_header.count;
    auto &header = *page_header.tools;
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
    // The history's marks for this folder's files, once (a folder may hold thousands).
    played_.clear();
    if (s_.history != nullptr) {
        played_gen_ = s_.history->generation();
        const std::string prefix = folder_ + "/";
        for (const auto &h : s_.history->entries())
            if (h.path.compare(0, prefix.size(), prefix) == 0 && h.path.find('/', prefix.size()) == std::string::npos)
                played_.emplace(h.path, h);
    }
    items_->set_specs(entries_.size(), [this](size_t i) {
        TileSpec t = entry_tile(entries_[i], s_.thumbnails);
        if (const auto it = played_.find(entries_[i].path); it != played_.end()) mark_played(&t, &it->second);
        if (has_menu(i)) t.on_menu = [this, i](Ui &u) { item_menu(u, i); };
        return t;
    });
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
    // A file played (back from the player) or marked: its watched mark or progress.
    if (s_.history != nullptr && s_.history->generation() != played_gen_) {
        played_gen_ = s_.history->generation();
        if (!folder_.empty() && !entries_.empty()) {
            const bool had = ui.has_focus_within(items_);
            const size_t at = items_->focused_index();
            show_items();
            if (had && !ui.pointer_active()) items_->focus_index(ui, at);  // the pointer: where the wheel left it
        }
    }
    // New thumbnails, or the thumbnailer just started (libVLC comes up after the page was built: the
    // tiles made before it asked for none): in place, as on Home (KIT-GAP(cell-refresh)). The drives'
    // list has none.
    if (s_.thumbnails != nullptr && (s_.thumbnails->generation() != thumbs_gen_ || !thumbs_seen_)) {
        thumbs_seen_ = true;
        thumbs_gen_ = s_.thumbnails->generation();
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
        ui::add_crumb_chevron(*crumbs_);
    };
    auto crumb = [this](const std::string &text, bool last) {
        ui::add_crumb(*crumbs_, text, last);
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

namespace {

// What the player can play of a folder's entries, in their order: videos, music and discs.
std::vector<platform::FileEntry> playable(const std::vector<platform::FileEntry> &entries) {
    std::vector<platform::FileEntry> out;
    for (const auto &x : entries)
        if (x.kind == platform::FileKind::Video || x.kind == platform::FileKind::Audio || is_disc(x)) out.push_back(x);
    return out;
}

}  // namespace

bool BrowsePage::has_menu(size_t i) const {
    if (folder_.empty() || i >= entries_.size()) return false;
    const auto &e = entries_[i];
    return e.kind == platform::FileKind::Folder || e.kind == platform::FileKind::Video ||
           e.kind == platform::FileKind::Audio || is_disc(e);
}

void BrowsePage::item_menu(Ui &ui, size_t i) {
    if (!has_menu(i)) return;
    const platform::FileEntry e = entries_[i];
    if (e.kind == platform::FileKind::Folder && !is_disc(e)) {
        // The folder's own videos and music (not its subfolders'), in name order.
        auto d = std::make_unique<Dialog>(e.name, tr("The videos and music in this folder"));
        auto play = [this, path = e.path](Ui &u, bool shuffle) {
            std::vector<platform::FileEntry> entries;
            std::string err;
            platform::list_folder(path, &entries, &err, 5000);
            auto files = playable(entries);
            if (files.empty()) {
                u.toast(tr("There is nothing to play in this folder."));
                return;
            }
            std::mt19937 rng{std::random_device{}()};
            const size_t first = shuffle ? std::uniform_int_distribution<size_t>(0, files.size() - 1)(rng) : 0;
            play_files(u, std::move(files), first, shuffle);
        };
        d->add_button(tr("Play all"), [play](Ui &u) { play(u, false); });
        d->add_button(tr("Shuffle"), [play](Ui &u) { play(u, true); });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(ui, std::move(d));
        return;
    }
    auto d = std::make_unique<Dialog>(display_name(e.name));
    d->add_button(tr("Play"), [this, i](Ui &u) { activate(u, i); });
    // Music playing in the background: more music can join its queue (a video would stop it there).
    if (e.kind == platform::FileKind::Audio && s_.has_queue && s_.has_queue() && s_.enqueue) {
        d->add_button(tr("Play next"), [this, e](Ui &u) { s_.enqueue(u, e, true); });
        d->add_button(tr("Add to the queue"), [this, e](Ui &u) { s_.enqueue(u, e, false); });
        d->set_panel_width(1440);  // five buttons in one row
    }
    // A video's watched mark (the history's), set or cleared by hand.
    if (s_.history != nullptr && (e.kind == platform::FileKind::Video || is_disc(e))) {
        const HistoryEntry *h = history_of(s_.history, e.path);
        const bool watched = h != nullptr && h->watched;
        d->add_button(watched ? tr("Mark as not watched") : tr("Mark as watched"), [this, e, watched](Ui &u) {
            s_.history->set_watched(e.path, e.name, !watched, s_.ctx->pool());
            u.toast(watched ? tr("Marked as not watched") : tr("Marked as watched"));
        });
        d->set_panel_width(1240);
    }
    // This file first, then the rest of the folder's in a random order.
    d->add_button(tr("Shuffle this folder"), [this, e](Ui &u) {
        auto files = playable(entries_);
        size_t at = 0;
        for (size_t k = 0; k < files.size(); ++k)
            if (files[k].path == e.path) at = k;
        play_files(u, std::move(files), at, true);
    });
    d->add_button(tr("Cancel"));
    vplayer::ui::show_dialog(ui, std::move(d));
}

void BrowsePage::play_files(Ui &, std::vector<platform::FileEntry> files, size_t index, bool shuffle) {
    if (files.empty() || !s_.play_queue) return;
    s_.play_queue(std::move(files), index, shuffle);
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
