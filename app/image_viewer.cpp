// SPDX-License-Identifier: GPL-3.0-or-later
#include "image_viewer.hpp"

#include "app_settings.hpp"
#include "library.hpp"
#include "thumbnails.hpp"
#include "tr.hpp"
#include "ui/theme.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace vplayer {

using namespace wnk::ui;
namespace input = wnk::input;
namespace render = wnk::render;
using wnk::render::Color;
namespace col = vplayer::ui::col;
namespace metric = vplayer::ui::metric;

namespace {

constexpr const char *kCat = "vplayer";
constexpr float kInfoSeconds = 4;

bool is_press(const input::ActionEvent &e) { return e.phase == input::Phase::Press; }

std::string upper_extension(const std::string &name) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return {};
    std::string e = name.substr(dot + 1);
    for (char &c : e) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return e.size() <= 5 ? e : std::string();
}

// The folder's name, or the host of an address.
std::string place_of(const std::string &path) {
    std::string p = path;
    if (const size_t q = p.find('?'); q != std::string::npos) p.resize(q);
    const size_t slash = p.rfind('/');
    if (slash == std::string::npos || slash == 0) return {};
    p.resize(slash);
    const size_t prev = p.rfind('/');
    return prev == std::string::npos ? p : p.substr(prev + 1);
}

}  // namespace

ImageViewerScreen::ImageViewerScreen(Services &services, std::shared_ptr<ImageLoader> loader, std::vector<wnk::platform::FileEntry> queue,
                                     size_t index)
    : Screen("pictures"), s_(services), loader_(std::move(loader)), queue_(std::move(queue)),
      index_(std::min(index, queue_.empty() ? size_t{0} : queue_.size() - 1)) {
    set_background(render::kBlack);

    image_ = &add<ImageView>("");
    image_->set_width(Dim::fill());
    image_->set_height(Dim::fill());
    image_->set_fit(ImageFit::Contain);
    image_->set_animate(true);
    image_->name = "viewer.image";

    spinner_ = &add<Spinner>(72);
    spinner_->set_align(Align::Center, Align::Center);

    message_ = &add<Label>("");
    message_->set_font_size(26);
    message_->set_color(col::text_soft);
    message_->set_text_align(Align::Center);
    message_->set_max_lines(3);
    message_->set_align(Align::Center, Align::Center);
    message_->set_visible(false);

    // The name and details, at the top as in the player.
    auto &overlay = add<View>();
    overlay.set_padding(Insets{metric::screen_x, metric::screen_y, metric::screen_x, metric::screen_y});
    auto &titles = overlay.add<Column>(2);
    info_ = &titles;
    titles.set_align(Align::Start, Align::Start);
    titles.set_background(Color{col::panel.r, col::panel.g, col::panel.b, 1.0f}, 20);
    titles.set_padding(Insets::xy(24, 10));
    title_ = &titles.add<Label>("");
    title_->set_font_size(30);
    title_->set_bold(true);
    title_->set_max_lines(1);
    detail_ = &titles.add<Label>("");
    detail_->set_font_size(18);
    detail_->set_color(col::text_soft);
    detail_->set_max_lines(1);

    // The panel, as the player's bar (PlayerScreen::apply_bar_look): opaque; at the screen's bottom edge
    // (Distance from the edge 0, the default) a band across the whole screen, further up a rounded bar
    // 40 further in from the sides. Hidden until Down.
    const float m = static_cast<float>(std::clamp(s_.settings != nullptr ? s_.settings->bar_margin : 0, 0, 160));
    const bool band = m <= 0;
    const float side = band ? 0 : m + 40;
    auto &bottom = add<View>();
    bottom.set_padding(Insets{side, metric::screen_y, side, m});
    auto &bar = bottom.add<Row>(20);
    bar_ = &bar;
    bar.set_align(Align::Stretch, Align::End);
    bar.set_justify(Align::Center);
    bar.set_padding(band ? Insets{metric::screen_x, 36, metric::screen_x, 48} : Insets{40, 24, 40, 24});
    bar.set_background(Color{col::panel.r, col::panel.g, col::panel.b, 1.0f}, band ? 0 : 32);
    // The bar's opacity, as the player's: the whole panel's and the name box's (their backgrounds opaque).
    const float alpha = static_cast<float>(std::clamp(s_.settings != nullptr ? s_.settings->bar_opacity : 100, 40, 100)) / 100.0f;
    bar.set_opacity(alpha);
    titles.set_opacity(alpha);
    auto round = [&bar](const char *icon, const std::string &label, ClickHandler h) {
        auto &b = bar.add<ui::IconButton>(ui::icon(icon), label, std::move(h), 88);
        b.set_background(col::raised, 44);
        b.set_align(Align::Start, Align::Center);
        return &b;
    };
    prev_btn_ = round("prev", tr("Previous picture"), [this](Ui &u) { step(u, -1); });
    play_btn_ = &bar.add<ui::IconButton>(ui::icon("play-dark"), tr("Play"), [this](Ui &u) { toggle_slideshow(u); }, 120);
    play_btn_->set_background(render::kWhite, 60);
    play_btn_->set_align(Align::Start, Align::Center);
    play_btn_->name = "viewer.play";
    next_btn_ = round("next", tr("Next picture"), [this](Ui &u) { step(u, +1); });
    bar.set_visible(false);

    catcher_ = &add<View>();
    catcher_->set_focusable(true);
    catcher_->set_focus_ring(false);
    catcher_->set_size(1, 1);
    catcher_->set_align(Align::Start, Align::Start);
    catcher_->name = "viewer.catcher";
}

ImageViewerScreen::~ImageViewerScreen() {
    if (ticket_ != 0) loader_->cancel(ticket_);
    loader_->clear_prefetch();
}

void ImageViewerScreen::on_show(Ui &ui) {
    Screen::on_show(ui);
    // Thumbnailing (libVLC decoding videos) waits: it would compete with making the pictures.
    if (s_.thumbnails != nullptr) s_.thumbnails->set_paused(true);
    ui.focus(catcher_);
    if (!started_ && !queue_.empty()) {
        started_ = true;
        open(ui, index_);
    }
}

void ImageViewerScreen::on_hide(Ui &ui) {
    Screen::on_hide(ui);
    if (s_.thumbnails != nullptr) s_.thumbnails->set_paused(false);
}

void ImageViewerScreen::open(Ui &ui, size_t index, bool quiet) {
    (void)ui;
    if (queue_.empty()) return;
    index_ = std::min(index, queue_.size() - 1);
    if (ticket_ != 0) loader_->cancel(ticket_);
    ticket_ = 0;
    reported_ = false;
    width_ = height_ = 0;
    image_->set_url("");
    message_->set_visible(false);
    spinner_->set_visible(true);
    const auto &e = queue_[index_];
    WNK_LOGI(kCat, "image viewer: open %zu/%zu: %s", index_ + 1, queue_.size(), loggable(e.path).c_str());
    update_details();
    if (bar_->visible()) set_info(true);  // with the panel: until it hides
    else if (!quiet) set_info(true, kInfoSeconds);
    prev_btn_->set_enabled(index_ > 0);
    next_btn_->set_enabled(index_ + 1 < queue_.size());
    slide_left_ = slide_seconds();
    ticket_ = loader_->request(e, [this](const ImageLoader::Result &r) {
        ticket_ = 0;
        loaded(r);
    });
    // The neighbours, made ahead when they need making (the next one first).
    loader_->clear_prefetch();
    if (index_ + 1 < queue_.size()) loader_->prefetch(queue_[index_ + 1]);
    if (index_ > 0) loader_->prefetch(queue_[index_ - 1]);
}

void ImageViewerScreen::loaded(const ImageLoader::Result &r) {
    if (r.width > 0 && r.height > 0) {
        width_ = r.width;
        height_ = r.height;
        update_details();
    }
    if (!r.url.empty()) {
        image_->set_url(r.url);
        return;
    }
    switch (r.problem) {
        case ImageLoader::Problem::TooLarge: show_problem(tr("This picture is too large to show.")); break;
        case ImageLoader::Problem::NoSpace: show_problem(tr("Not enough free space to show this picture.")); break;
        case ImageLoader::Problem::NotReady: show_problem(tr("The player is still starting. Try again in a moment.")); break;
        default: show_problem(tr("Pylon cannot open this picture.")); break;
    }
}

void ImageViewerScreen::show_problem(const std::string &text) {
    spinner_->set_visible(false);
    message_->set_text(text);
    message_->set_visible(true);
    if (!reported_) {
        reported_ = true;
        WNK_LOGI(kCat, "image viewer: failed %zu/%zu", index_ + 1, queue_.size());
    }
}

void ImageViewerScreen::update_details() {
    const auto &e = queue_[index_];
    title_->set_text(display_name(e.name));
    std::string detail;
    const std::string place = place_of(e.path);
    if (queue_.size() > 1) {
        detail = tr("{folder} · {index} of {count}", {{"folder", place},
                                                      {"index", std::to_string(index_ + 1)},
                                                      {"count", std::to_string(queue_.size())}});
    } else {
        detail = place;
    }
    auto add = [&detail](const std::string &part) {
        if (part.empty()) return;
        detail += (detail.empty() ? "" : " · ") + part;
    };
    add(upper_extension(e.name));
    if (width_ > 0 && height_ > 0) add(std::to_string(width_) + " × " + std::to_string(height_));
    if (e.size > 0) add(format_bytes(e.size));
    detail_->set_text(detail);
}

void ImageViewerScreen::set_info(bool visible, float seconds) {
    info_->set_visible(visible);
    info_left_ = visible ? seconds : 0;
}

float ImageViewerScreen::slide_seconds() const {
    return static_cast<float>(s_.settings != nullptr ? s_.settings->slideshow_s : 5);
}

void ImageViewerScreen::step(Ui &ui, int by) {
    if (by < 0 ? index_ == 0 : index_ + 1 >= queue_.size()) return;
    open(ui, by < 0 ? index_ - 1 : index_ + 1);
}

void ImageViewerScreen::show_panel(Ui &ui) {
    idle_s_ = 0;
    if (bar_->visible()) return;
    bar_->set_visible(true);
    set_info(true);
    ui.focus(play_btn_);
}

void ImageViewerScreen::hide_panel(Ui &ui) {
    if (!bar_->visible()) return;
    bar_->set_visible(false);
    set_info(false);
    ui.snap_focus_ring();
    ui.focus(catcher_);
}

void ImageViewerScreen::toggle_slideshow(Ui &ui) {
    (void)ui;
    playing_ = !playing_;
    play_btn_->set_icon(ui::icon(playing_ ? "pause-dark" : "play-dark"));
    play_btn_->set_label(playing_ ? tr("Pause") : tr("Play"));
    slide_left_ = slide_seconds();
    if (playing_ && s_.ctx != nullptr) wake_ = s_.ctx->keep_screen_on("slideshow");
    else wake_.release();
    WNK_LOGI(kCat, "image viewer: slideshow %s (%.0f s)", playing_ ? "on" : "off", slide_left_);
}

void ImageViewerScreen::update(Ui &ui, float dt) {
    Screen::update(ui, dt);
    if (info_left_ > 0) {
        info_left_ -= dt;
        if (info_left_ <= 0) set_info(false);
    }
    if (bar_->visible() && s_.settings != nullptr && (idle_s_ += dt) >= static_cast<float>(s_.settings->bar_hide_s))
        hide_panel(ui);
    // The slideshow counts once the picture shows (or failed): a slow one is not skipped.
    if (playing_ && reported_ && queue_.size() > 1 && (slide_left_ -= dt) <= 0) {
        open(ui, index_ + 1 < queue_.size() ? index_ + 1 : 0, true);
        return;
    }
    if (reported_ || image_->url().empty()) return;
    if (image_->state() == ImageView::State::Ready) {
        reported_ = true;
        spinner_->set_visible(false);
        WNK_LOGI(kCat, "image viewer: ready %zu/%zu", index_ + 1, queue_.size());
    } else if (image_->state() == ImageView::State::Failed) {
        show_problem(tr("Pylon cannot open this picture."));
    }
}

bool ImageViewerScreen::on_action(Ui &ui, const input::ActionEvent &e) {
    using input::Action;
    if (e.phase == input::Phase::Release) return Screen::on_action(ui, e);
    idle_s_ = 0;
    switch (e.action) {
        case Action::PlayPause:
            if (is_press(e)) toggle_slideshow(ui);
            return true;
        case Action::Play:
        case Action::Pause:
            if (is_press(e) && playing_ != (e.action == Action::Play)) toggle_slideshow(ui);
            return true;
        case Action::Rewind:
        case Action::ChannelDown:
            step(ui, -1);
            return true;
        case Action::FastForward:
        case Action::ChannelUp:
            step(ui, +1);
            return true;
        default: break;
    }
    if (bar_->visible()) {
        // The panel: Up hides it, the arrows move between its buttons, OK presses one.
        if (e.action == Action::Up) {
            if (is_press(e)) hide_panel(ui);
            return true;
        }
        return Screen::on_action(ui, e);
    }
    switch (e.action) {
        case Action::Left: step(ui, -1); return true;
        case Action::Right: step(ui, +1); return true;
        case Action::Confirm:
            if (is_press(e)) set_info(!info_->visible());
            return true;
        case Action::Down:
            if (is_press(e)) show_panel(ui);
            return true;
        case Action::Up:
            if (is_press(e)) set_info(true, kInfoSeconds);
            return true;
        default: return Screen::on_action(ui, e);
    }
}

bool ImageViewerScreen::on_back(Ui &ui) {
    if (bar_->visible()) hide_panel(ui);  // the panel first, then the viewer
    else close(ui);
    return true;
}

void ImageViewerScreen::close(Ui &ui) {
    if (closing_) return;
    closing_ = true;
    wake_.release();
    if (ticket_ != 0) loader_->cancel(ticket_);
    ticket_ = 0;
    loader_->clear_prefetch();
    WNK_LOGI(kCat, "image viewer: closed");
    if (on_leave_) {
        LeaveHook hook = std::move(on_leave_);
        on_leave_ = nullptr;
        hook(ui);
        return;
    }
    if (auto *nav = dynamic_cast<Navigator *>(parent()); nav != nullptr) nav->pop(ui);
}

}  // namespace vplayer
