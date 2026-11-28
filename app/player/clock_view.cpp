// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/clock_view.hpp"

#include "player/subtitle_text.hpp"
#include "subtitle_look.hpp"

#include "wnk/log.hpp"
#include "wnk/ui/ui.hpp"

#include <algorithm>
#include <climits>
#include <ctime>

namespace vplayer {

namespace media = wnk::media;
namespace render = wnk::render;
using wnk::Rect;
using wnk::render::Color;

namespace {

constexpr const char *kCat = "player";

Color rgb_colour(uint32_t rgb, float opacity) {
    return {((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f,
            std::clamp(opacity, 0.0f, 1.0f)};
}

}  // namespace

ClockView::ClockView(std::string font_file) : font_file_(std::move(font_file)) {
    set_width(wnk::ui::Dim::fill());
    set_height(wnk::ui::Dim::fill());
}

ClockView::~ClockView() { release_textures(); }

void ClockView::set_look(const ClockLook &look) {
    if (look == look_) return;
    look_ = look;
    minute_ = -1;  // the format may have changed
    dirty_ = true;
}

void ClockView::update(wnk::ui::Ui &ui, float dt) {
    View::update(ui, dt);
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    const int minute = tm.tm_yday * 1440 + tm.tm_hour * 60 + tm.tm_min;
    if (minute == minute_) return;
    minute_ = minute;
    std::string text = format_clock(tm.tm_hour, tm.tm_min, look_.leading_zero, look_.ampm);
    if (text != text_) {
        text_ = std::move(text);
        dirty_ = true;
    }
}

void ClockView::release_textures() {
    if (renderer_ != nullptr)
        for (const Piece &p : pieces_)
            if (p.id != render::kNoTexture) renderer_->destroy_texture(p.id);
    pieces_.clear();
    ink_w_ = ink_h_ = 0;
}

void ClockView::make_textures(render::Renderer &r) {
    release_textures();
    const int px = static_cast<int>(1080 * clock_scale(look_.size) + 0.5f);
    if (!ass_->set_track(clock_ass_header(look_, px))) return;
    media::SubtitleCue cue;
    cue.start_us = 0;
    cue.end_us = int64_t{24} * 3600 * 1000000;  // shown whenever it is drawn (at one second)
    cue.ass_events.push_back(plain_ass_event(text_, 1));
    ass_->add_events(cue);
    std::vector<media::AssRenderer::Region> regions;
    bool changed = false;
    if (!ass_->render(1000000, 1920, 1080, 1920, 1080, &regions, &changed) || regions.empty()) return;
    int l = INT_MAX, t = INT_MAX, rr = INT_MIN, b = INT_MIN;
    for (const auto &g : regions) {
        l = std::min(l, g.x);
        t = std::min(t, g.y);
        rr = std::max(rr, g.x + g.width);
        b = std::max(b, g.y + g.height);
    }
    for (const auto &g : regions) {
        Piece p;
        p.id = r.create_texture(g.width, g.height, g.rgba.data());
        p.at = {static_cast<float>(g.x - l), static_cast<float>(g.y - t), static_cast<float>(g.width),
                static_cast<float>(g.height)};
        pieces_.push_back(p);
    }
    ink_w_ = static_cast<float>(rr - l);
    ink_h_ = static_cast<float>(b - t);
}

void ClockView::draw(wnk::ui::Ui &ui) {
    render::Renderer &r = ui.renderer();
    renderer_ = &r;
    if (text_.empty()) return;
    if (!ass_tried_) {
        ass_tried_ = true;
        std::string err;
        ass_ = media::AssRenderer::create(font_file_, &err);
        if (ass_ == nullptr) WNK_LOGW(kCat, "clock: no libass (%s), plain text", err.c_str());
    }
    if (dirty_) {
        dirty_ = false;
        if (ass_ != nullptr) make_textures(r);
    }

    // What is drawn: libass's ink, or else the kit's text (measured).
    const float px = 1080 * clock_scale(look_.size);
    const bool styled = !pieces_.empty();
    render::TextStyle ts;
    ts.font = ui.theme().bold != render::kNoFont ? ui.theme().bold : ui.theme().regular;
    ts.size = px;
    const float w = styled ? ink_w_ : r.measure_text(ts, text_);
    const float h = styled ? ink_h_ : r.line_height(ts);

    // Its corner of the screen, the distances in from that corner's edges (to the text's edge).
    const Rect a = frame();
    const float mx = static_cast<float>(std::clamp(look_.margin_x, 0, 100));
    const float my = static_cast<float>(std::clamp(look_.margin_y, 0, 100));
    const float tx = look_.right() ? a.x + a.w - mx - w : a.x + mx;
    const float ty = look_.bottom() ? a.y + a.h - my - h : a.y + my;
    if (styled) {
        for (const Piece &p : pieces_)
            if (p.id != render::kNoTexture)
                r.draw_image(p.id, {tx + p.at.x, ty + p.at.y, p.at.w, p.at.h}, ui.fade(render::kWhite));
        return;
    }
    // Without libass: an outline from eight offset copies (as the kit's subtitles have it).
    const float baseline = ty + r.ascent(ts);
    const float outline = px * outline_fraction(look_.outline);
    if (outline > 0 && look_.outline_opacity() > 0) {
        render::TextStyle dark = ts;
        dark.color = ui.fade(rgb_colour(look_.outline_colour, look_.outline_opacity()));
        static constexpr float kDirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.7f, 0.7f}, {-0.7f, 0.7f},
                                              {0.7f, -0.7f}, {-0.7f, -0.7f}};
        for (const auto &d : kDirs) r.draw_text(dark, {tx + d[0] * outline, baseline + d[1] * outline}, text_);
    }
    ts.color = ui.fade(rgb_colour(look_.colour, look_.text_opacity()));
    r.draw_text(ts, {tx, baseline}, text_);
}

}  // namespace vplayer
