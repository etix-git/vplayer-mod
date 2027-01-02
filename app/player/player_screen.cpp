// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/player_screen.hpp"

#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

#include "ui/dialogs.hpp"
#include "ui/fit.hpp"
#include "app_settings.hpp"

#include "vlc_engine.hpp"

#include "network.hpp"
#include "pip.hpp"

#include "music.hpp"
#include "thumbnails.hpp"
#include "toast_place.hpp"

#include "library.hpp"
#include "subtitle_encoding.hpp"
#include "tr.hpp"
#include "player/clock_view.hpp"
#include "player/fallback_fonts.hpp"
#include "player/vlc_vars.hpp"
#include "ui/theme.hpp"

#include "wnk/log.hpp"
#include "wnk/render/renderer.hpp"
#include "wnk/ui/forms.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <ctime>
#include <sys/stat.h>
#include <utility>

namespace vplayer {

using namespace wnk::ui;
using wnk::Rect;
using wnk::Size;
using wnk::render::Color;
namespace input = wnk::input;
namespace render = wnk::render;
namespace platform = wnk::platform;
namespace col = vplayer::ui::col;

namespace {

constexpr const char *kCat = "player";
std::string lower_ascii(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool ends_with(const std::string &s, const char *end) {
    const size_t n = std::char_traits<char>::length(end);
    return s.size() >= n && s.compare(s.size() - n, n, end) == 0;
}
constexpr int64_t kSkipMs = 10000, kJumpMs = 30000;
// The theme's (Settings → Appearance), set before any player opens.
const Color &kPanel = col::panel;
const Color &kSheet = col::sheet;
const Color &kButton = col::raised;  // opaque: nothing in the player is see-through
// Picture in picture's buttons (PlayerScreen::show_pip_buttons): the corners' and the middle one's size, and
// how far the corners' are from the box's edges.
constexpr float kPipButton = 56, kPipPlay = 80, kPipInset = 14;

const float kSpeeds[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 3.0f, 4.0f};
const std::vector<std::string> kSpeedNames = {"0.25×", "0.5×", "0.75×", "1×", "1.25×", "1.5×", "1.75×", "2×", "3×", "4×"};
// The control bar's sizes offered, percent (PlayerScreen::set_bar_percent): 100, the first look, down to half.
constexpr int kBarPercents[] = {50, 60, 70, 80, 90, 100};
const char *const kDeinterlace[] = {"", "yadif", "yadif2x", "bob", "linear", "blend", "x"};
const std::vector<std::string> kDeinterlaceNames = {N_("Off"), "Yadif", "Yadif (2×)", "Bob", N_("Linear"), N_("Blend"), "X"};
const std::vector<std::string> kVolumeNames = {"100 %", "125 %", "150 %", "175 %", "200 %"};
const std::vector<std::string> kRepeatNames = {N_("Off"), N_("This file"), N_("Folder")};
const std::vector<std::string> kSleepNames = {N_("Off"),    N_("15 min"), N_("30 min"),          N_("45 min"),
                                              N_("60 min"), N_("90 min"), N_("End of this file")};
const int kSleepMinutes[] = {0, 15, 30, 45, 60, 90, -1};


std::string delay_text(float seconds) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%+.2f", seconds);
    return tr("{seconds} s", {{"seconds", std::fabs(seconds) < 0.001f ? std::string("0") : std::string(buf)}});
}

// A table's English names (N_), translated for a Choice.
std::vector<std::string> translated(const std::vector<std::string> &names) {
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const auto &n : names) out.push_back(tr(n));
    return out;
}

bool is_press(const input::ActionEvent &e) { return e.phase == input::Phase::Press; }
bool is_press_or_repeat(const input::ActionEvent &e) { return e.phase != input::Phase::Release; }

}  // namespace

// ==== controls =======================================================================================

// The seek bar: focused, Left/Right skip (faster while held); OK pauses. Chapter starts are ticks.
class SeekBar : public View {
 public:
    explicit SeekBar(PlayerScreen &screen) : screen_(screen) {
        set_focusable(true);
        set_focus_ring(false, 18);  // draws its own focus state (a bigger knob); the fading ring is a pill
        set_height(Dim::fixed(36));
        accessible_label = tr("Position");
    }
    float progress = 0;               // 0..1
    float scale = 1;                  // the bar's size (PlayerScreen::bar_scale)
    std::vector<float> marks;         // chapter starts, 0..1
    float a = -1, b = -1;             // A-B repeat, 0..1
    int64_t length_ms = 0;            // 0: unknown (a stream), no time balloon

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action == input::Action::Left || e.action == input::Action::Right) {
            if (!is_press_or_repeat(e)) return true;
            const int64_t step = e.held_ms > 3000 ? 60000 : e.held_ms > 1000 ? kJumpMs : kSkipMs;
            screen_.skip(ui, e.action == input::Action::Left ? -step : step);
            flash_until_ = Clock::now() + std::chrono::milliseconds(kFlashMs);
            return true;
        }
        if (e.action == input::Action::Confirm) {
            if (!is_press(e)) return true;
            // A click (OK with the pointer shown is a click only): to that place. OK from the arrows,
            // or on a stream of unknown length, pauses.
            Playback *p = screen_.playback();
            const Rect s = screen_rect();
            if (ui.focus_source() == FocusSource::Pointer && p != nullptr && p->length_ms() > 0 && s.w > 0) {
                const float at = std::clamp((ui.pointer_position().x - s.x) / s.w, 0.0f, 1.0f);
                WNK_LOGI(kCat, "seek bar: clicked at %.0f %%", at * 100);
                screen_.skip(ui, static_cast<int64_t>(at * static_cast<float>(p->length_ms())) - p->time_ms());
                return true;
            }
            screen_.toggle_pause(ui);
            return true;
        }
        return false;
    }

 protected:
    void draw(Ui &ui) override {
        render::Renderer &r = ui.renderer();
        const Rect f = frame();
        const bool focused = ui.is_focused(this);
        const float h = (focused ? 14 : 10) * scale;
        const Rect track{f.x, f.y + (f.h - h) / 2, f.w, h};
        r.fill_rect(track, ui.fade(Color::hex(0x3A3A48FF)), h / 2);
        if (a >= 0) {
            const float bx = b >= 0 ? b : progress;
            r.fill_rect({track.x + track.w * a, track.y - 4, track.w * std::max(0.0f, bx - a), h + 8},
                        ui.fade(Color::hex(0x6A6A78FF)), 3);
        }
        const float p = std::clamp(progress, 0.0f, 1.0f);
        r.fill_rect({track.x, track.y, track.w * p, h}, ui.fade(col::accent), h / 2);
        for (float m : marks) {
            if (m <= 0.001f) continue;
            r.fill_rect({track.x + track.w * m - 2, track.y, 4, h}, ui.fade(col::panel_mark));
        }
        const float knob = (focused ? 40 : 26) * scale;
        r.fill_rect({track.x + track.w * p - knob / 2, f.y + (f.h - knob) / 2, knob, knob}, ui.fade(render::kWhite),
                    knob / 2);
        if (focused) {
            r.stroke_rect({track.x + track.w * p - knob / 2 - 6, f.y + (f.h - knob) / 2 - 6, knob + 12, knob + 12},
                          ui.fade(col::accent), 3, knob / 2 + 6);
        }
        // The pointer resting on the bar: a line where a click goes, and its time in a balloon.
        const Rect s = screen_rect();
        const wnk::Point at = ui.pointer_position();
        const float knob_top = f.y + (f.h - knob) / 2 - (focused ? 6 : 0);
        if (focused && ui.pointer_active() && s.w > 0 && s.contains(at)) {
            const float frac = std::clamp((at.x - s.x) / s.w, 0.0f, 1.0f);
            const float x = track.x + track.w * frac;
            r.fill_rect({x - 1.5f, f.y, 3, f.h}, ui.fade(render::kWhite), 1.5f);
            draw_balloon(ui, x, knob_top, frac, 1);
        } else if (focused) {
            // From the arrows: the position over the knob, fading out after the last press (wall
            // time: the frame rate does not matter).
            const float left_ms = std::chrono::duration<float, std::milli>(flash_until_ - Clock::now()).count();
            if (left_ms > 0) draw_balloon(ui, track.x + track.w * p, knob_top, p, std::min(1.0f, left_ms / kFadeMs));
        }
    }

 private:
    using Clock = std::chrono::steady_clock;
    static constexpr int kFlashMs = 1500;
    static constexpr float kFadeMs = 300;

    // A rounded balloon in the theme's accent with the time at `frac`, its tail pointing down at `x`,
    // its bottom above `top`. The body stays within the bar, and its size follows the bar's like the
    // rest of it: a small bar kept the full-size balloon, which rose past the bar's top edge.
    void draw_balloon(Ui &ui, float x, float top, float frac, float alpha) {
        if (length_ms <= 0 || alpha <= 0) return;
        render::Renderer &r = ui.renderer();
        const Rect f = frame();
        const float k = scale;
        render::TextStyle ts;
        ts.font = ui.theme().bold != render::kNoFont ? ui.theme().bold : ui.theme().regular;
        ts.size = 28 * k;
        const std::string text = clock_text(static_cast<int64_t>(frac * static_cast<float>(length_ms)));
        const float tw = r.measure_text(ts, text);
        const float w = tw + 28 * k, h = r.line_height(ts) + 12 * k, radius = 12 * k, tail = 8 * k;
        const float bottom = top - 6 * k - tail;
        const float bx = std::clamp(x - w / 2, f.x, std::max(f.x, f.x + f.w - w));
        const Rect body{bx, bottom - h, w, h};
        // The theme's colours, read each frame (Settings → Appearance → Theme).
        auto tone = [&](Color c) { return ui.fade(c.with_alpha(c.a * alpha)); };
        r.fill_rect(body, tone(col::accent), radius);
        r.stroke_rect(body, tone(col::panel), 1.5f, radius);
        // The tail: narrowing strips (the renderer has no triangles), kept off the rounded corners.
        const float tx = std::clamp(x, body.x + radius, body.x + body.w - radius);
        for (int i = 0; i < 4; ++i) {
            const float sw = (12.0f - 3.0f * static_cast<float>(i)) * k;
            r.fill_rect({tx - sw / 2, bottom + 2.0f * k * static_cast<float>(i), sw, 2 * k}, tone(col::accent));
        }
        ts.color = tone(col::on_accent);
        r.draw_text(ts, {body.x + (w - tw) / 2, body.y + 6 * k + r.ascent(ts)}, text);
    }

    PlayerScreen &screen_;
    Clock::time_point flash_until_{};  // the arrows' balloon shows until then
};

// The big play/pause button, white by default (PlayerScreen::play_colour).
class PlayPauseButton : public View {
 public:
    explicit PlayPauseButton(PlayerScreen &screen) : screen_(screen) {
        set_focusable(true);
        play_ = &add<ImageView>(ui::icon("play-dark"));
        pause_ = &add<ImageView>(ui::icon("pause-dark"));
        for (ImageView *i : {play_, pause_}) {
            i->set_fit(ImageFit::Contain);
            i->set_align(Align::Center, Align::Center);
        }
        set_look(1, 1);
        set_paused(false);
    }
    void set_paused(bool paused) {
        play_->set_visible(paused);
        pause_->set_visible(!paused);
        accessible_label = paused ? tr("Play") : tr("Pause");
    }
    // The bar's size (PlayerScreen::bar_scale): 120 across at 1. Its colour: 0 none (the other
    // buttons' dark one, a light icon), 1 white, 2 the theme's accent (a dark icon on both).
    void set_look(float k, int colour) {
        set_size(120 * k, 120 * k);
        set_background(colour == 0 ? kButton : colour == 2 ? col::accent : render::kWhite, 60 * k);
        set_focus_ring(true, 60 * k);
        play_->set_url(ui::icon(colour == 0 ? "play" : "play-dark"));
        pause_->set_url(ui::icon(colour == 0 ? "pause" : "pause-dark"));
        for (ImageView *i : {play_, pause_}) i->set_size(50 * k, 50 * k);
    }
    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (is_press(e)) screen_.toggle_pause(ui);
        return true;
    }

 private:
    PlayerScreen &screen_;
    ImageView *play_ = nullptr, *pause_ = nullptr;
};

// A label measured with 2 units of slack: at the TV's 1.5× scale the rounded glyph widths can exceed
// the measured width, and the text was cut to "…" (as theme.cpp's Chip).
class SlackLabel : public Label {
 public:
    using Label::Label;

 protected:
    Size measure_content(Ui &ui, Size available) override {
        Size m = Label::measure_content(ui, available);
        m.w = std::min(m.w + 2, available.w);
        return m;
    }
};

// A round-ended button with text (the speed, "1.25×").
class PillButton : public View {
 public:
    PillButton(std::string text, std::string label, ClickHandler on_click) : on_click_(std::move(on_click)) {
        set_height(Dim::fixed(88));
        set_padding(Insets::xy(32, 0));
        set_background(kButton, 44);
        set_focusable(true);
        set_focus_ring(true, 44);
        accessible_label = std::move(label);
        text_ = &add<SlackLabel>(std::move(text));
        text_->set_font_size(30);
        text_->set_bold(true);
        text_->set_align(Align::Center, Align::Center);
    }
    void set_text(std::string t) { text_->set_text(std::move(t)); }
    // The bar's size (PlayerScreen::bar_scale): 88 high at 1.
    void set_scale(float k) {
        set_height(Dim::fixed(88 * k));
        set_padding(Insets::xy(32 * k, 0));
        set_background(kButton, 44 * k);
        set_focus_ring(true, 44 * k);
        text_->set_font_size(30 * k);
    }
    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm || !on_click_) return false;
        if (is_press(e)) on_click_(ui);
        return true;
    }

 private:
    Label *text_;
    ClickHandler on_click_;
};

// A choice in a list (an audio track, a chapter): a row with a mark when it is the current one.
class OptionRow : public FormRow {
 public:
    OptionRow(std::string label, bool selected, ClickHandler on_pick, std::string detail = {})
        : FormRow(std::move(label)), selected_(selected), detail_(std::move(detail)), on_pick_(std::move(on_pick)) {}

 protected:
    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm || !on_pick_) return false;
        if (is_press(e)) on_pick_(ui);
        return true;
    }
    void draw_value(Ui &ui, const Rect &area) override {
        render::Renderer &r = ui.renderer();
        float right = area.x + area.w;
        if (selected_) {
            const float d = 22;
            r.fill_rect({right - d, area.y + (area.h - d) / 2, d, d}, ui.fade(col::accent), d / 2);
            r.fill_rect({right - d + 7, area.y + (area.h - d) / 2 + 7, 8, 8}, ui.fade(col::on_accent), 4);
            right -= d + 16;
        }
        if (!detail_.empty()) {
            render::TextStyle s;
            s.font = ui.theme().regular;
            s.size = ui.theme().small_size;
            s.color = ui.fade(colours(ui).text_muted);  // dark on the focused row's white
            const float w = r.measure_text(s, detail_);
            r.draw_text(s, {right - w, area.y + (area.h - r.line_height(s)) / 2 + r.ascent(s)}, detail_);
        }
    }
    float value_width(Ui &ui) const override {
        float w = selected_ ? 38 : 0;
        if (!detail_.empty()) {
            render::TextStyle s;
            s.font = ui.theme().regular;
            s.size = ui.theme().small_size;
            w += ui.renderer().measure_text(s, detail_) + 8;
        }
        return w;
    }

 private:
    bool selected_;
    std::string detail_;
    ClickHandler on_pick_;
};

// A colour among the subtitle colours (the 16 basic ones and the accent orange): Choice's Left/Right
// and list, with a swatch before the name.
class SubtitleColourChoice : public ui::ColourChoice {
 public:
    using Pick = std::function<void(Ui &, uint32_t)>;
    SubtitleColourChoice(std::string label, uint32_t rgb, Pick on_pick)
        : ui::ColourChoice(std::move(label), names(), rgbs(), index_of(rgb), [on_pick](Ui &ui, int i) {
              on_pick(ui, subtitle_colours()[static_cast<size_t>(i)].rgb);
          }) {}

 private:
    static std::vector<std::string> names() {
        std::vector<std::string> out;
        for (const auto &c : subtitle_colours()) out.push_back(tr(c.name));
        return out;
    }
    static std::vector<uint32_t> rgbs() {
        std::vector<uint32_t> out;
        for (const auto &c : subtitle_colours()) out.push_back(c.rgb);
        return out;
    }
    static int index_of(uint32_t rgb) {
        const auto &list = subtitle_colours();
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].rgb == rgb) return static_cast<int>(i);
        return 0;
    }
};

// An Info row. The kit's ValueRow draws its whole value right-aligned, so a long one (a file name, a
// stream's address) ran over the label; this one shortens it in the middle to the room it has, keeping
// the end (the extension). Worked out again only when the value or the room changes.
class InfoRow : public ValueRow {
 public:
    using ValueRow::ValueRow;

 protected:
    void draw_value(Ui &ui, const Rect &area) override {
        render::Renderer &r = ui.renderer();
        const render::TextStyle s{ui.theme().regular, ui.theme().text_size, ui.fade(colours(ui).text_muted)};
        if (value() != fit_for_ || area.w != fit_room_) {
            fit_for_ = value();
            fit_room_ = area.w;
            fit_ = ui::fit_middle(fit_for_, area.w, [&](std::string_view t) { return r.measure_text(s, t); });
            fit_w_ = r.measure_text(s, fit_);
        }
        const float lh = r.line_height(s);
        r.draw_text(s, {area.right() - fit_w_, area.y + (area.h - lh) * 0.5f + r.ascent(s)}, fit_);
    }

 private:
    std::string fit_for_, fit_;
    float fit_room_ = -1, fit_w_ = 0;
};

// ==== the side panel =================================================================================

class PlayerPanel : public View {
 public:
    enum Tab { TabAudio = 0, TabSubtitles, TabVideo, TabPlayback, TabQueue, TabInfo, TabPlayer };

    explicit PlayerPanel(PlayerScreen &screen) : screen_(screen) {
        set_align(Align::End, Align::Stretch);
        set_background(kSheet, 32);
        set_focus_scope(true, true);  // arrows stay inside while it is open
        auto &row = add<Row>(0);
        row.set_width(Dim::fill());
        row.set_height(Dim::fill());
        // The tabs down the left, on a darker strip; the selected tab's rows to the right.
        auto &strip = row.add<View>();
        strip_ = &strip;
        strip.set_height(Dim::fill());
        strip.set_background(col::background, 32);
        strip.set_padding(Insets{18, 32, 18, 32});
        tabs_ = &strip.add<ui::SideTabs>(std::vector<std::string>{tr("Audio"), tr("Subtitles"), tr("Video"), tr("Playback"),
                                                                  tr("Queue"), tr("Info"), tr("Player")},
                                         [this](Ui &ui, int t) { show_tab(ui, t, false); },
                                         std::vector<std::string>{"tab-audio", "tab-subtitles", "tab-video", "tab-playback",
                                                                  "tab-queue", "tab-info", "tab-player"});
        tabs_->set_width(Dim::fill());
        auto &scroll = row.add<ScrollView>();
        scroll.set_width(Dim::fill());
        scroll.set_height(Dim::fill());
        scroll.set_padding(Insets{28, 32, 32, 32});
        scroll_ = &scroll;
        rows_ = &scroll.add<Column>(6);
        set_tabs_mode(ui::SideTabs::Text);
    }

    int tab() const { return tab_; }

    // The tabs as text (the first look), icons or both (the Player tab's "Tabs"): the strip takes the
    // width they need, the rows keep theirs, so the whole panel narrows or widens.
    void set_tabs_mode(int mode) {
        tabs_mode_ = std::clamp(mode, 0, 2);
        tabs_->set_mode(tabs_mode_);
        strip_->set_width(Dim::fixed(kTabsWidths[tabs_mode_]));
        set_width(Dim::fixed(panel_width()));
    }
    float panel_width() const { return kRowsWidth + kTabsWidths[tabs_mode_]; }
    void refresh_rows(Ui &ui) { refresh(ui); }  // the tab again (something it shows changed), focus kept

    // The Info tab's numbers (frames, bitrate) change while it is open: brought up to date every second,
    // in place (update_info). The track tabs follow the engine, which switches tracks on its own threads.
    void update(Ui &ui, float dt) override {
        View::update(ui, dt);
        follow_tracks(ui, dt);
        // A queue row to focus once the dialog that changed the queue has gone (it gives the focus
        // back to the row it was opened from, which the change rebuilt).
        if (queue_focus_ >= 0 && ui.dialog_count() == 0) {
            focus_queue_row(ui, static_cast<size_t>(queue_focus_));
            queue_focus_ = -1;
        }
        if (!visible() || tab_ != TabInfo) return;
        info_s_ += dt;
        if (info_s_ >= 1) {
            info_s_ = 0;
            update_info(ui);
        }
    }

    void show_tab(Ui &ui, int t, bool focus_rows) {
        static const char *const names[] = {"audio", "subtitles", "video", "playback", "queue", "info", "player"};
        tab_ = t;
        moving_ = -1;
        tabs_->set_selected(t);
        if (t >= 0 && t <= TabPlayer) WNK_LOGI(kCat, "panel tab %s", names[t]);
        // The control bar shows behind the panel only while the Player tab's bar rows have the focus
        // (on_descendant_focused): a new tab starts without it.
        screen_.set_bar_preview(false);
        rebuild(ui);
        scroll_->scroll_to(0, false);
        if (focus_rows) {
            // The tab row is a focus scope that returns to the tab it last held: give it the selected
            // one first, or Up from the rows lands on whichever tab is nearest (and selects it).
            ui.focus(&tabs_->tab(t));
            ui.focus_within(rows_);
        }
    }

    void focus_tab(Ui &ui) { ui.focus(&tabs_->tab(tab_)); }

    // The Player tab: the control bar shows behind the panel while its own rows have the focus, to see
    // their change; on the tabs and the subtitles' rows it fades out (as when idle), so the subtitles
    // show where and how they will be, not lifted above it.
    void on_descendant_focused(Ui &ui, View *child, View *focused) override {
        View::on_descendant_focused(ui, child, focused);
        if (!visible() || tab_ != TabPlayer || focused == nullptr) return;
        screen_.set_bar_preview(std::find(bar_rows_.begin(), bar_rows_.end(), focused) != bar_rows_.end());
    }

    // The rows' part and the strip's by tabs mode: text, icons (a 76 square tab), icons and text.
    static constexpr float kRowsWidth = 880, kTabsWidths[] = {240, 112, 292};

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (moving_ >= 0 && moving(ui, e)) return true;
        if (e.action == input::Action::Back) {
            if (is_press(e)) screen_.close_panel(ui);
            return true;
        }
        // From the rows, Left that no row took (a choice or a slider takes it to change its value) and
        // Up from the top row go back to the selected tab, never to whichever tab is nearest (moving
        // onto a tab selects it).
        // Right from the tabs goes to the top of the rows, not to the row level with the tab. On the
        // key's release: moved at the press, its repeats would reach a slider there and change it.
        if (e.action == input::Action::Right && ui.has_focus_within(tabs_)) {
            if (e.phase == input::Phase::Release) {
                scroll_->scroll_to(0);
                ui.focus_within(rows_);
            }
            return true;
        }
        const bool left = e.action == input::Action::Left, up = e.action == input::Action::Up;
        if ((left || up) && ui.has_focus_within(rows_) && ui.focused() != nullptr &&
            (left || !has_row_above(*rows_, ui.focused()->screen_rect()))) {
            if (e.phase != input::Phase::Release) focus_tab(ui);
            return true;
        }
        return View::on_action(ui, e);
    }

 private:
    static bool has_row_above(View &v, const wnk::Rect &r) {
        for (const auto &c : v.children()) {
            if (!c->visible()) continue;
            if (c->focusable() && c->enabled() && c->screen_rect().y + c->screen_rect().h <= r.y + 1) return true;
            if (has_row_above(*c, r)) return true;
        }
        return false;
    }

    void section(const std::string &text) {
        auto &l = rows_->add<Label>(text);
        l.set_font_size(22);
        l.set_bold(true);
        l.set_color(col::accent);
        l.set_padding(Insets{6, 14, 0, 2});
    }

    void rebuild(Ui &ui) {
        bar_rows_.clear();  // destroyed with the rows
        info_rows_.clear();
        info_labels_.clear();
        rows_->clear_children();
        if (tab_ == TabPlayer) {  // the player's own look: no playback needed
            build_player();
            return;
        }
        if (tab_ == TabQueue) {
            build_queue();
            return;
        }
        Playback *p = screen_.playback();
        PlayerSettings &st = screen_.settings();
        if (p == nullptr) return;
        switch (tab_) {
            case TabAudio: build_audio(ui, *p, st); break;
            case TabSubtitles: build_subtitles(ui, *p, st); break;
            case TabVideo: build_video(ui, *p, st); break;
            case TabPlayback: build_playback(ui, *p, st); break;
            default: build_info(*p); break;
        }
    }

    // Re-shows the tab, keeping focus on the same row (after a choice that changes the list). Focus
    // outside the rows (on the tabs) stays where it is.
    void refresh(Ui &ui) {
        size_t index = rows_->children().size();
        for (size_t i = 0; i < rows_->children().size(); ++i)
            if (ui.has_focus_within(rows_->children()[i].get())) index = i;
        rebuild(ui);
        if (index < rows_->children().size()) ui.focus(rows_->children()[index].get());
    }

    // A track the viewer picked that the engine has not taken yet (it switches on its own thread: the
    // TV decoder reloads, libVLC passes through "none" first). Shown as the current one until the
    // engine has reported it for kConfirmS, or kPendingS passes (refused: the engine's own shows).
    struct Pick {
        uint64_t of = 0;  // PlayerScreen::opened(): another file forgets it
        int id = 0;
        float age = -1, match = 0;  // age < 0: nothing pending
    };
    static constexpr float kPollS = 0.25f, kConfirmS = 1.0f, kPendingS = 8.0f;

    bool active(const Pick &k) const { return k.age >= 0 && k.of == screen_.opened(); }
    void pick(Pick &k, const char *what, int id) {
        k = Pick{screen_.opened(), id, 0, 0};
        WNK_LOGI(kCat, "panel: %s track %d picked", what, id);
    }
    int current(const Pick &k, int engine) const { return active(k) ? k.id : engine; }

    // What the track rows were built from: another current track or list size re-shows the tab.
    struct Shown {
        int audio = -2, spu = -2, video = -2;
        size_t audio_n = 0, spu_n = 0, video_n = 0;
        bool operator==(const Shown &o) const {
            return audio == o.audio && spu == o.spu && video == o.video && audio_n == o.audio_n && spu_n == o.spu_n &&
                   video_n == o.video_n;
        }
    };

    // Ages the picks (also while the panel is hidden) and re-shows a track tab whose rows no longer
    // say what the engine has: a pick taken or refused, a subtitle file loaded and selected.
    void follow_tracks(Ui &ui, float dt) {
        track_s_ += dt;
        if (track_s_ < kPollS) return;
        const float step = track_s_;
        track_s_ = 0;
        Playback *p = screen_.playback();
        if (p == nullptr) return;
        auto age = [&](Pick &k, const char *what, int engine) {
            k.age += step;
            k.match = engine == k.id ? k.match + step : 0;
            if (k.match >= kConfirmS) {
                k.age = -1;
            } else if (k.age >= kPendingS) {
                WNK_LOGW(kCat, "panel: %s track %d not taken, showing %d", what, k.id, engine);
                k.age = -1;
            }
        };
        if (active(audio_pick_)) age(audio_pick_, "audio", p->audio_track());
        if (active(spu_pick_)) age(spu_pick_, "subtitle", p->subtitle_track());
        if (active(video_pick_)) age(video_pick_, "video", p->video_track());
        const bool track_tab = tab_ == TabAudio || tab_ == TabSubtitles || tab_ == TabVideo;
        if (!visible() || !track_tab || ui.top_dialog() != nullptr) return;
        Shown now = shown_;
        if (tab_ == TabAudio) {
            now.audio = current(audio_pick_, p->audio_track());
            now.audio_n = p->audio_tracks().size();
        } else if (tab_ == TabSubtitles) {
            now.spu = current(spu_pick_, p->subtitle_track());
            now.spu_n = p->subtitle_tracks().size();
        } else if (show_video_tracks(*p)) {
            now.video = current(video_pick_, p->video_track());
            now.video_n = p->video_tracks().size();
        }
        if (!(now == shown_)) refresh(ui);
    }

    // The TV decoder plays the video track it opened with: no choice there.
    static bool show_video_tracks(const Playback &p) { return !p.video_plane() && p.video_tracks().size() > 1; }

    void build_audio(Ui &, Playback &p, PlayerSettings &st) {
        section(tr("TRACK"));
        const auto tracks = p.audio_tracks();
        const int cur = current(audio_pick_, p.audio_track());
        shown_.audio = cur;
        shown_.audio_n = tracks.size();
        if (tracks.empty()) rows_->add<ValueRow>(tr("No audio track"), "");
        for (const auto &t : tracks) {
            rows_->add<OptionRow>(t.name, t.id == cur, [this, id = t.id](Ui &ui) {
                pick(audio_pick_, "audio", id);
                screen_.playback()->set_audio_track(id);
                refresh(ui);
            });
        }
        // Another file's sound as one more track (a dubbed language, a commentary).
        rows_->add<ValueRow>(tr("Audio from another file"),
                             screen_.added_audio().empty() ? tr("From this folder") : screen_.added_audio(),
                             [this](Ui &ui) { screen_.offer_audio_files(ui); });
        section(tr("ADJUST"));
        auto &delay = rows_->add<Slider>(tr("Audio delay"), -5.0f, 5.0f, 0.05f, st.audio_delay_ms / 1000.0f,
                                         [this](Ui &, float v) {
                                             screen_.settings().audio_delay_ms = std::lround(v * 1000);
                                             screen_.playback()->set_audio_delay_ms(screen_.settings().audio_delay_ms);
                                         });
        delay.set_format(delay_text);
        delay.set_description(tr("Positive when the sound comes too early"));
        std::vector<std::string> eq{tr("Off")};
        for (auto &n : p.equalizer_presets()) eq.push_back(tr(n));
        const bool custom_ok = eq.size() == static_cast<size_t>(AudioEffects::kCustomEqualizer) + 1;  // VLC 3's 18
        if (custom_ok) eq.push_back(tr("Custom"));
        section(tr("EFFECTS"));
        rows_->add<ui::CachedChoice>(tr("Equalizer"), eq, st.equalizer + 1, [this](Ui &ui, int i) {
            screen_.settings().equalizer = i - 1;
            screen_.apply_effects(ui);
            refresh(ui);  // "Adjust the bands" comes and goes with Custom
        });
        if (custom_ok && st.equalizer == AudioEffects::kCustomEqualizer)
            rows_->add<ValueRow>(tr("Adjust the bands"), tr("10 bands and preamp"), [this](Ui &ui) { adjust_bands(ui); });
        rows_->add<ui::CachedChoice>(tr("Volume boost"), kVolumeNames, (st.volume - 100) / 25, [this](Ui &ui, int i) {
            screen_.settings().volume = 100 + i * 25;
            screen_.apply_effects(ui);
        });
        rows_->add<ui::CachedChoice>(tr("Stereo mode"),
                           std::vector<std::string>{tr("Stereo"), tr("Mono"), tr("Left only"), tr("Right only"), tr("Reversed")},
                           st.stereo, [this](Ui &ui, int i) {
                               screen_.settings().stereo = i;
                               screen_.apply_effects(ui);
                           }).set_description(tr("Mono mixes both sides together"));
        rows_->add<Toggle>(tr("Normalise loudness"), st.normalize, [this](Ui &ui, bool on) {
            screen_.settings().normalize = on;
            screen_.apply_effects(ui);
        });
        rows_->add<Toggle>(tr("Wider stereo"), st.widen, [this](Ui &ui, bool on) {
            screen_.settings().widen = on;
            screen_.apply_effects(ui);
        });
        rows_->add<Toggle>(tr("Compressor"), st.compressor, [this](Ui &ui, bool on) {
            screen_.settings().compressor = on;
            screen_.apply_effects(ui);
        }).set_description(tr("Quiet and loud parts closer together"));
        rows_->add<Toggle>(tr("Spatializer"), st.spatializer, [this](Ui &ui, bool on) {
            screen_.settings().spatializer = on;
            screen_.apply_effects(ui);
        }).set_description(tr("The sound of a room"));
        auto &pitch = rows_->add<Slider>(tr("Pitch"), -12, 12, 1, static_cast<float>(st.pitch), [this](Ui &ui, float v) {
            screen_.settings().pitch = static_cast<int>(std::lround(v));
            screen_.apply_effects(ui);
        });
        pitch.set_format([](float v) {
            const int n = static_cast<int>(std::lround(v));
            return n == 0 ? tr("Unchanged")
                          : trn("{sign}{n} semitone", "{sign}{n} semitones", std::abs(n), {{"sign", n > 0 ? "+" : "-"}});
        });
        if (!p.video_plane() && p.video_tracks().empty()) {  // no video: VLC can draw the sound
            rows_->add<ui::CachedChoice>(tr("Visualisation"), translated(visual_effect_names()), st.visual, [this](Ui &ui, int i) {
                screen_.settings().visual = i;
                screen_.apply_effects(ui);
            });
        }
        if (p.video_plane() && st.effects().active())
            rows_->add<ValueRow>(tr("With effects on"), tr("the TV gets decoded stereo PCM"), [](Ui &) {});
    }

    void build_subtitles(Ui &, Playback &p, PlayerSettings &st) {
        section(tr("TRACK"));
        const int cur = current(spu_pick_, p.subtitle_track());
        const auto tracks = p.subtitle_tracks();
        shown_.spu = cur;
        shown_.spu_n = tracks.size();
        for (const auto &t : tracks) {
            rows_->add<OptionRow>(t.name, t.id == cur, [this, id = t.id](Ui &ui) {
                pick(spu_pick_, "subtitle", id);
                screen_.playback()->set_subtitle_track(id);
                refresh(ui);
            });
        }
        rows_->add<ValueRow>(tr("Load a subtitle file"), tr("From this folder"), [this](Ui &ui) { pick_subtitle_file(ui); });
        rows_->add<ValueRow>(tr("Download subtitles"), "OpenSubtitles", [this](Ui &ui) { screen_.download_subtitles(ui); });
        // A second line of subtitles from a text file (another language), on the other side.
        rows_->add<ValueRow>(tr("Second subtitle"), screen_.second_subtitle().empty() ? tr("Off") : screen_.second_subtitle(),
                             [this](Ui &ui) { screen_.offer_subtitle_files(ui, true); });
        if (p.has_teletext())  // its pages, not only its subtitles
            rows_->add<ValueRow>(tr("Teletext"), tr("Pages from 100"), [this](Ui &ui) { screen_.open_teletext(ui); });
        section(tr("ADJUST"));
        auto &delay = rows_->add<Slider>(tr("Subtitle delay"), -10.0f, 10.0f, 0.05f, st.subtitle_delay_ms / 1000.0f,
                                         [this](Ui &, float v) {
                                             screen_.settings().subtitle_delay_ms = std::lround(v * 1000);
                                             screen_.playback()->set_subtitle_delay_ms(screen_.settings().subtitle_delay_ms);
                                         });
        delay.set_format(delay_text);
        delay.set_description(tr("Positive when the text comes too early"));
        std::vector<std::string> encodings;
        for (const auto &e : subtitle_encodings()) encodings.push_back(tr(e.label));
        const int enc_at = subtitle_encoding_index(screen_.subtitle_encoding());
        rows_->add<ui::CachedChoice>(tr("Text encoding"), encodings, enc_at, [this](Ui &, int i) {
            screen_.change_subtitle_encoding(subtitle_encodings()[static_cast<size_t>(i)].name);
        }).set_description(tr("When the letters are wrong; the file reopens here"));
    }

    void add_to_playlist(Ui &ui) {
        const auto &e = screen_.current();
        const PlaylistItem item{display_name(e.name), e.path, {}, {}, -1};
        auto add = [this, item](Ui &u, const std::string &name) {
            const bool added = my_playlists_add(screen_.my_playlists(), name, item);
            screen_.save_my_playlists();
            u.toast(added ? tr("Added to {playlist}", {{"playlist", name}})
                          : tr("{playlist} has it already.", {{"playlist", name}}));
        };
        auto d = std::make_unique<Dialog>(tr("Add to a playlist"), display_name(e.name));
        int n = 0;
        for (const auto &l : *screen_.my_playlists()) {
            if (n++ >= 6) break;
            d->add_button(l.name, [add, name = l.name](Ui &u) { add(u, name); });
        }
        d->add_button(tr("New playlist…"), [this, add](Ui &u) {
            auto nd = std::make_unique<Dialog>(tr("New playlist"), tr("Its name:"));
            auto &field = nd->body().add<TextField>(tr("Weekend films"));
            // OK on the keyboard creates it at once.
            field.set_on_submit([add](Ui &u2, const std::string &name) {
                if (name.empty()) return;
                add(u2, name);
                u2.dismiss_dialog(u2.top_dialog());
            });
            nd->add_button(tr("Create"), [add, &field](Ui &u2) {
                if (!field.text().empty()) add(u2, field.text());
            });
            nd->add_button(tr("Cancel"));
            vplayer::ui::show_dialog(u, std::move(nd));
            u.focus(&field);
        });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    void ask_time(Ui &ui) {
        Playback *p = screen_.playback();
        if (p == nullptr) return;
        auto d = std::make_unique<Dialog>(tr("Jump to time"),
                                          tr("Hours, minutes and seconds: 1:23:45, 83:10, or seconds: 95. "
                                             "This file is {length} long.",
                                             {{"length", clock_text(p->length_ms())}}));
        auto &field = d->body().add<TextField>(clock_text(p->time_ms()));
        auto go = [this](Ui &u, const std::string &text) {
            const int64_t ms = parse_clock(text);
            Playback *pb = screen_.playback();
            if (ms < 0 || pb == nullptr) {
                u.toast(tr("That is not a time (try 1:23:45)."));
                return false;
            }
            if (pb->length_ms() > 0 && ms > pb->length_ms()) {
                u.toast(tr("The file is only {length} long.", {{"length", clock_text(pb->length_ms())}}));
                return false;
            }
            pb->seek_ms(ms);
            u.toast(tr("Jumping to {time}", {{"time", clock_text(ms)}}));
            screen_.close_panel(u);
            return true;
        };
        field.set_on_submit([go](Ui &u, const std::string &text) {
            if (go(u, text)) u.dismiss_dialog(u.top_dialog());
        });
        d->add_button(tr("Go"), [go, &field](Ui &u) { go(u, field.text()); });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(ui, std::move(d));
        ui.focus(&field);
    }

    // The custom equalizer: a slider per band (and the preamp), applied as they move.
    void adjust_bands(Ui &ui) {
        static const char *const names[] = {N_("Preamp"), "60 Hz", "170 Hz", "310 Hz", "600 Hz", "1 kHz",
                                            "3 kHz",         "6 kHz", "12 kHz", "14 kHz", "16 kHz"};
        auto d = std::make_unique<Dialog>(tr("Equalizer bands"), tr("Each from -20 to +20 dB."));
        auto &bands = screen_.settings().eq_bands;
        // Eleven sliders are taller than the screen: they scroll, following the focus.
        auto &scroll = d->body().add<ScrollView>();
        scroll.set_height(Dim::fixed(420));
        scroll.set_width(Dim::fill());
        auto &list = scroll.add<Column>(8);
        list.set_width(Dim::fill());
        for (size_t b = 0; b < bands.size(); ++b) {
            auto &s = list.add<Slider>(tr(names[b]), -20.0f, 20.0f, 1.0f, bands[b], [this, b](Ui &u, float v) {
                screen_.settings().eq_bands[b] = v;
                screen_.apply_effects(u);
            });
            s.set_format([](float v) {
                char buf[16];
                std::snprintf(buf, sizeof buf, "%+.0f dB", static_cast<double>(v));
                return std::string(buf);
            });
        }
        d->add_button(tr("Flat"), [this](Ui &u) {
            screen_.settings().eq_bands = {};
            screen_.apply_effects(u);
        });
        d->add_button(tr("Done"));
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    void pick_subtitle_file(Ui &ui) { screen_.offer_subtitle_files(ui); }

    void build_video(Ui &, Playback &p, PlayerSettings &st) {
        section(tr("PICTURE"));
        if (p.can_snapshot()) rows_->add<ValueRow>(tr("Take a snapshot"), tr("To the USB drive"), [this](Ui &ui) { screen_.take_snapshot(ui); });
        std::vector<std::string> aspects;
        for (int i = 0; i < static_cast<int>(AspectMode::Count); ++i) aspects.emplace_back(tr(aspect_name(static_cast<AspectMode>(i))));
        rows_->add<ui::CachedChoice>(tr("Aspect ratio"), aspects, static_cast<int>(st.aspect), [this](Ui &, int i) {
            screen_.settings().aspect = static_cast<AspectMode>(i);
            screen_.apply_picture();
        });
        rows_->add<ui::CachedChoice>(tr("Crop"), translated(crop_names()), st.crop, [this](Ui &, int i) {
            screen_.settings().crop = i;
            screen_.apply_picture();
        });
        auto &zoom = rows_->add<Slider>(tr("Zoom"), 100, 300, 5, static_cast<float>(st.zoom), [this](Ui &, float v) {
            screen_.settings().zoom = static_cast<int>(v);
            screen_.apply_picture();
        });
        zoom.set_format([](float v) { return std::to_string(static_cast<int>(v)) + " %"; });
        if (!p.video_plane()) {  // drawn by the app: the TV decoder's picture cannot turn
            rows_->add<ui::CachedChoice>(tr("Rotate"), std::vector<std::string>{tr("None"), tr("90° right"), "180°", tr("90° left")}, st.rotate,
                               [this](Ui &, int i) {
                                   screen_.settings().rotate = i;
                                   screen_.apply_picture();
                               });
            rows_->add<Toggle>(tr("Mirror"), st.mirror, [this](Ui &, bool on) {
                screen_.settings().mirror = on;
                screen_.apply_picture();
            });
        }
        if (p.can_filter_video()) {
            rows_->add<ui::CachedChoice>(tr("Deinterlace"), translated(kDeinterlaceNames), st.deinterlace, [this](Ui &, int i) {
                screen_.settings().deinterlace = i;
                screen_.playback()->set_deinterlace(kDeinterlace[i]);
            });
        }
        // Picture in picture's box, for every file (pip.hpp): taken at the next return to the box.
        section(tr("PICTURE IN PICTURE"));
        rows_->add<ui::CachedChoice>(tr("Corner"), std::vector<std::string>{tr("Top left"), tr("Top right"), tr("Bottom left"), tr("Bottom right")},
                                     screen_.pip_corner(), [this](Ui &, int i) { screen_.set_pip_place(i, screen_.pip_size()); });
        rows_->add<ui::CachedChoice>(tr("Size"), std::vector<std::string>{"XS", "S", "M", "L", "XL"}, screen_.pip_size(),
                                     [this](Ui &, int i) { screen_.set_pip_place(screen_.pip_corner(), i); });
        if (p.can_filter_video()) {
            section(tr("ADJUSTMENTS"));
            rows_->add<Toggle>(tr("Adjust colours"), st.adjust.enabled, [this](Ui &ui, bool on) {
                screen_.settings().adjust.enabled = on;
                screen_.playback()->set_picture_adjust(screen_.settings().adjust);
                refresh(ui);
            });
            if (st.adjust.enabled) {
                auto slider = [this](const std::string &name, float lo, float hi, float step, float PictureAdjust::*field) {
                    auto &s = rows_->add<Slider>(name, lo, hi, step, screen_.settings().adjust.*field,
                                                 [this, field](Ui &, float v) {
                                                     screen_.settings().adjust.*field = v;
                                                     screen_.playback()->set_picture_adjust(screen_.settings().adjust);
                                                 });
                    s.set_format([](float v) {
                        char b[16];
                        std::snprintf(b, sizeof b, "%.2f", v);
                        return std::string(b);
                    });
                };
                slider(tr("Brightness"), 0, 2, 0.05f, &PictureAdjust::brightness);
                slider(tr("Contrast"), 0, 2, 0.05f, &PictureAdjust::contrast);
                slider(tr("Saturation"), 0, 3, 0.05f, &PictureAdjust::saturation);
                slider(tr("Gamma"), 0.5f, 2, 0.05f, &PictureAdjust::gamma);
                slider(tr("Hue"), -180, 180, 5, &PictureAdjust::hue);
            }
        }
        if (show_video_tracks(p)) {
            const auto tracks = p.video_tracks();
            section(tr("VIDEO TRACK"));
            const int cur = current(video_pick_, p.video_track());
            shown_.video = cur;
            shown_.video_n = tracks.size();
            for (const auto &t : tracks) {
                rows_->add<OptionRow>(t.name, t.id == cur, [this, id = t.id](Ui &ui) {
                    pick(video_pick_, "video", id);
                    screen_.playback()->set_video_track(id);
                    refresh(ui);
                });
            }
        }
    }

    void build_playback(Ui &, Playback &p, PlayerSettings &st) {
        if (p.seekable() && screen_.history() != nullptr) {
            // Bookmarks: kept with the file's history entry; OK on one jumps there.
            const std::string path = screen_.current().path;
            section(tr("BOOKMARKS"));
            rows_->add<ValueRow>(tr("Add a bookmark here"), clock_text(p.time_ms()), [this, path](Ui &ui) {
                Playback *pb = screen_.playback();
                if (pb == nullptr) return;
                const int64_t at = pb->time_ms();
                const bool added = screen_.history()->add_bookmark(path, screen_.current().name, at, screen_.pool());
                ui.toast(added ? tr("Bookmark at {time}", {{"time", clock_text(at)}}) : tr("There is a bookmark there already."));
                refresh(ui);
            });
            for (const int64_t b : screen_.history()->bookmarks(path)) {
                rows_->add<ValueRow>(tr("Bookmark"), clock_text(b), [this, b](Ui &ui) {
                    if (Playback *pb = screen_.playback()) pb->seek_ms(b);
                    screen_.close_panel(ui);
                });
            }
            section(tr("POSITION"));
        }
        if (screen_.my_playlists() != nullptr)
            rows_->add<ValueRow>(tr("Add to a playlist"), tr("Your playlists"), [this](Ui &ui) { add_to_playlist(ui); });
        if (p.seekable()) {
            rows_->add<ValueRow>(tr("Jump to time"), clock_text(p.time_ms()), [this](Ui &ui) { ask_time(ui); });
            rows_->add<ValueRow>(tr("Start from the beginning"), "", [this](Ui &ui) {
                screen_.restart_file(ui);
                screen_.close_panel(ui);
            });
        }
        if (p.can_step_frame())
            rows_->add<ValueRow>(tr("Next frame"), tr("Pauses; each OK is one frame"), [this](Ui &) { screen_.playback()->step_frame(); });
        section(tr("SPEED AND REPEAT"));
        if (p.can_change_rate()) {
            rows_->add<ui::CachedChoice>(tr("Speed"), kSpeedNames, st.speed, [this](Ui &, int i) {
                screen_.settings().speed = i;
                screen_.apply_speed();
            });
        } else {
            rows_->add<ValueRow>(tr("Speed"), tr("1× · not with the TV decoder"), [](Ui &ui) {
                ui.toast(tr("Other speeds work with the software decoder only, for now."));
            });
        }
        std::string ab = tr("Set start (A)");
        if (st.a_ms >= 0 && st.b_ms < 0) ab = tr("A {start} · set end (B)", {{"start", clock_text(st.a_ms)}});
        if (st.a_ms >= 0 && st.b_ms >= 0)
            ab = tr("{start} → {end} · OK clears", {{"start", clock_text(st.a_ms)}, {"end", clock_text(st.b_ms)}});
        rows_->add<ValueRow>(tr("A-B repeat"), ab, [this](Ui &ui) {
            PlayerSettings &s = screen_.settings();
            const int64_t t = screen_.playback()->time_ms();
            if (s.a_ms < 0) {
                s.a_ms = t;
            } else if (s.b_ms < 0 && t > s.a_ms + 500) {
                s.b_ms = t;
            } else {
                s.a_ms = s.b_ms = -1;
            }
            refresh(ui);
        });
        rows_->add<ui::CachedChoice>(tr("Repeat"), translated(kRepeatNames), st.repeat, [this](Ui &, int i) { screen_.settings().repeat = i; });
        rows_->add<Toggle>(tr("Play the next file automatically"), st.autoplay,
                           [this](Ui &, bool on) { screen_.settings().autoplay = on; });
        std::string sleep_label = tr("Sleep timer");
        if (st.sleep_left_s > 0)
            sleep_label = tr("Sleep timer · {time} left", {{"time", clock_text(static_cast<int64_t>(st.sleep_left_s * 1000))}});
        rows_->add<ui::CachedChoice>(sleep_label, translated(kSleepNames), st.sleep, [this](Ui &ui, int i) {
            PlayerSettings &s = screen_.settings();
            s.sleep = i;
            s.sleep_left_s = kSleepMinutes[i] > 0 ? kSleepMinutes[i] * 60.0f : 0;
            ui.toast(i == 0                         ? tr("Sleep timer off")
                     : kSleepMinutes[i] < 0 ? tr("The player stops at the end of this file")
                                            : tr("The player stops after {time}",
                                                 {{"time", tr(kSleepNames[static_cast<size_t>(i)])}}));
        });
        const auto titles = p.titles();
        if (!titles.empty()) {
            section(tr("TITLES"));
            // The longest non-menu title is the main film.
            size_t main = titles.size();
            for (size_t k = 0; k < titles.size(); ++k)
                if (!titles[k].menu && (main == titles.size() || titles[k].length_ms > titles[main].length_ms)) main = k;
            const int cur = p.title();
            for (size_t k = 0; k < titles.size(); ++k) {
                std::string detail = titles[k].length_ms > 0 ? clock_text(titles[k].length_ms) : std::string();
                if (k == main) detail = detail.empty() ? tr("Main film") : tr("Main film · {length}", {{"length", detail}});
                const bool menu = titles[k].menu;
                rows_->add<OptionRow>(titles[k].name, static_cast<int>(k) == cur,
                                      [this, k, menu](Ui &ui) {
                                          screen_.playback()->set_title(static_cast<int>(k));
                                          // The disc's menu: out of its way, for the remote's arrows.
                                          if (menu) screen_.close_panel(ui);
                                          else refresh(ui);
                                      },
                                      detail);
            }
        }
        const auto chapters = p.in_menu() ? std::vector<Chapter>{} : p.chapters();
        if (!chapters.empty()) {
            section(tr("CHAPTERS"));
            const int cur = p.chapter();
            for (size_t i = 0; i < chapters.size(); ++i) {
                rows_->add<OptionRow>(chapters[i].name, static_cast<int>(i) == cur,
                                      [this, i](Ui &ui) {
                                          screen_.playback()->set_chapter(static_cast<int>(i));
                                          refresh(ui);
                                      },
                                      clock_text(chapters[i].start_ms));
            }
        }
    }

    // The queue: shuffle, then its files, the playing one marked. OK on a file offers to play it now
    // or next, to move it (Up and Down then move it, OK or Back puts it down) or to take it out.
    void build_queue() {
        PlayQueue &q = screen_.queue();
        rows_->add<Toggle>(tr("Shuffle"), q.shuffled(), [this](Ui &ui, bool on) {
            PlayQueue &queue = screen_.queue();
            queue.set_shuffle(on, std::random_device{}());
            screen_.queue_changed();
            refresh(ui);
            ui.toast(on ? tr("Shuffled: this file first, the others in a random order")
                        : tr("Back in the order they had"));
        }).set_description(tr("The other files in a random order; off: back in their order"));
        section(trn("{n} FILE", "{n} FILES", static_cast<int64_t>(q.size())));
        queue_rows_ = rows_->children().size();
        for (size_t i = 0; i < q.size(); ++i) {
            std::string detail;
            if (static_cast<long>(i) == moving_) {
                detail = tr("Up and Down move it, OK puts it here");
            } else if (i == q.index()) {
                detail = tr("Playing");
            } else if (i == q.index() + 1) {
                detail = tr("Next");
            }
            rows_->add<OptionRow>(display_name(q.at(i).name), i == q.index(), [this, i](Ui &ui) { queue_options(ui, i); },
                                  detail);
        }
    }

    void focus_queue_row(Ui &ui, size_t i) {
        if (tab_ != TabQueue) return;
        rebuild(ui);
        const size_t row = queue_rows_ + std::min(i, screen_.queue().empty() ? size_t{0} : screen_.queue().size() - 1);
        if (row < rows_->children().size()) ui.focus(rows_->children()[row].get());
    }

    void queue_options(Ui &ui, size_t i) {
        if (moving_ >= 0) {  // OK while moving puts the file down
            moving_ = -1;
            focus_queue_row(ui, i);
            return;
        }
        PlayQueue &q = screen_.queue();
        if (i >= q.size()) return;
        const bool playing = i == q.index();
        auto d = std::make_unique<Dialog>(display_name(q.at(i).name),
                                          playing ? tr("Playing now") : tr("In the queue, {index} of {count}",
                                                                           {{"index", std::to_string(i + 1)},
                                                                            {"count", std::to_string(q.size())}}));
        if (!playing) {
            d->add_button(tr("Play now"), [this, i](Ui &u) {
                screen_.play_at(u, i);
                queue_focus_ = static_cast<int>(i);
            });
            if (i != q.index() + 1)
                d->add_button(tr("Play next"), [this, i](Ui &u) {
                    PlayQueue &queue = screen_.queue();
                    if (!queue.play_next(i)) return;
                    screen_.queue_changed();
                    queue_focus_ = static_cast<int>(queue.index() + 1);
                    u.toast(tr("Plays next"));
                });
        }
        if (q.size() > 1)
            d->add_button(tr("Move"), [this, i](Ui &) {
                moving_ = static_cast<int>(i);
                queue_focus_ = static_cast<int>(i);
            });
        if (!playing)
            d->add_button(tr("Remove"), [this, i](Ui &u) {
                PlayQueue &queue = screen_.queue();
                if (!queue.remove(i)) return;
                screen_.queue_changed();
                queue_focus_ = static_cast<int>(i);
                u.toast(tr("Removed from the queue"));
            });
        d->add_button(tr("Cancel"));
        d->set_panel_width(1240);  // the five buttons in one row
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    // A file being moved: Up and Down move it, OK and Back put it down; the rest of the panel waits.
    bool moving(Ui &ui, const input::ActionEvent &e) {
        using input::Action;
        if (tab_ != TabQueue) {
            moving_ = -1;
            return false;
        }
        if (e.action == Action::Back) {
            if (is_press(e)) {
                const auto at = static_cast<size_t>(moving_);
                moving_ = -1;
                focus_queue_row(ui, at);
            }
            return true;
        }
        if (e.action != Action::Up && e.action != Action::Down) return e.action == Action::Left || e.action == Action::Right;
        if (e.phase == input::Phase::Release) return true;
        const int delta = e.action == Action::Up ? -1 : +1;
        if (screen_.queue().move(static_cast<size_t>(moving_), delta)) {
            moving_ += delta;
            screen_.queue_changed();
        }
        focus_queue_row(ui, static_cast<size_t>(moving_));
        return true;
    }

    // The player's own look (kept in the settings, for every file): the control bar and how text
    // subtitles look. Each change shows at once.
    void build_player() {
        section(tr("CONTROL BAR"));
        auto &opacity = rows_->add<Slider>(tr("Opacity"), 40, 100, 5, static_cast<float>(screen_.bar_opacity()),
                                           [this](Ui &, float v) {
                                               screen_.set_bar_look(static_cast<int>(std::lround(v)), screen_.bar_margin());
                                           });
        opacity.set_format(percent);
        auto &margin = rows_->add<Slider>(tr("Distance from the edge"), 0, 160, 8, static_cast<float>(screen_.bar_margin()),
                                          [this](Ui &, float v) {
                                              screen_.set_bar_look(screen_.bar_opacity(), static_cast<int>(std::lround(v)));
                                          });
        margin.set_format(pixels);
        auto &hide = rows_->add<Slider>(tr("Hide after"), 1, 10, 1, static_cast<float>(screen_.bar_hide_s()),
                                        [this](Ui &, float v) { screen_.set_bar_hide_s(static_cast<int>(std::lround(v))); });
        hide.set_format([](float v) { return tr("{seconds} s", {{"seconds", std::to_string(std::lround(v))}}); });
        hide.set_description(tr("Idle, while a video plays"));
        auto &skips = rows_->add<Toggle>(tr("Skip buttons"), screen_.skip_buttons(),
                                         [this](Ui &, bool on) { screen_.set_skip_buttons(on); });
        skips.set_description(tr("−10 s and +10 s beside play"));
        auto &play = rows_->add<ui::CachedChoice>(tr("Play button colour"),
                                                  std::vector<std::string>{tr("None"), tr("White"), tr("Theme colour")},
                                                  screen_.play_colour(), [this](Ui &, int i) { screen_.set_play_colour(i); });
        std::vector<std::string> sizes;
        int size_at = 0;
        for (size_t i = 0; i < std::size(kBarPercents); ++i) {
            sizes.push_back(percent(static_cast<float>(kBarPercents[i])));
            if (kBarPercents[i] == screen_.bar_percent()) size_at = static_cast<int>(i);
        }
        auto &bar_size = rows_->add<ui::CachedChoice>(tr("Size"), sizes, size_at, [this](Ui &, int i) {
            screen_.set_bar_percent(kBarPercents[static_cast<size_t>(i)]);
        });
        bar_size.set_description(tr("Buttons, text and the seek bar"));
        bar_rows_ = {&opacity, &margin, &hide, &skips, &play, &bar_size};

        const SubtitleLook &l = screen_.subtitle_look();
        section(tr("SUBTITLES"));
        auto &size = rows_->add<ui::CachedChoice>(tr("Size"), std::vector<std::string>{tr("Small"), tr("Normal"), tr("Large"), tr("Huge")}, l.size,
                                        [this](Ui &ui, int i) { look(ui, [i](SubtitleLook &s) { s.size = i; }); });
        // Where VLC draws them (its own decoders), a change shows from the next line.
        size.set_description(tr("Text subtitles; styled (ASS) and picture ones keep their own look"));
        {
            int font_at = 0;
            auto fonts = screen_.subtitle_font_options(&font_at);
            std::vector<std::string> names;
            for (const auto &f : fonts) names.push_back(f.name);
            rows_->add<ui::CachedChoice>(tr("Font"), names, font_at, [this, fonts](Ui &ui, int i) {
                     screen_.change_subtitle_font(ui, fonts[static_cast<size_t>(i)].value);
                 }).set_description(tr("Text subtitles; styled (ASS) and picture ones keep their own look"));
        }
        rows_->add<SubtitleColourChoice>(tr("Colour"), l.colour,
                                 [this](Ui &ui, uint32_t c) { look(ui, [c](SubtitleLook &s) { s.colour = c; }); });
        rows_->add<Slider>(tr("Transparency"), 0, 90, 10, static_cast<float>(l.transparency), [this](Ui &ui, float v) {
                  look(ui, [v](SubtitleLook &s) { s.transparency = static_cast<int>(std::lround(v)); });
              }).set_format(percent);
        rows_->add<ui::CachedChoice>(tr("Position"), std::vector<std::string>{tr("Bottom"), tr("Top"), tr("Left"), tr("Right")}, l.position,
                           [this](Ui &ui, int i) { look(ui, [i](SubtitleLook &s) { s.position = i; }); });
        rows_->add<Slider>(tr("Distance from the edge"), 0, 300, 10, static_cast<float>(l.margin), [this](Ui &ui, float v) {
                  look(ui, [v](SubtitleLook &s) { s.margin = static_cast<int>(std::lround(v)); });
              }).set_format(pixels);

        section(tr("SUBTITLE OUTLINE"));
        rows_->add<ui::CachedChoice>(tr("Width"), std::vector<std::string>{tr("None"), tr("Thin"), tr("Normal"), tr("Thick"), tr("Heavy")}, l.outline,
                           [this](Ui &ui, int i) { look(ui, [i](SubtitleLook &s) { s.outline = i; }); });
        rows_->add<SubtitleColourChoice>(tr("Colour"), l.outline_colour,
                                 [this](Ui &ui, uint32_t c) { look(ui, [c](SubtitleLook &s) { s.outline_colour = c; }); });
        rows_->add<Slider>(tr("Transparency"), 0, 90, 10, static_cast<float>(l.outline_transparency), [this](Ui &ui, float v) {
                  look(ui, [v](SubtitleLook &s) { s.outline_transparency = static_cast<int>(std::lround(v)); });
              }).set_format(percent);

        section(tr("SUBTITLE BACKGROUND"));
        rows_->add<SubtitleColourChoice>(tr("Colour"), l.box_colour,
                                 [this](Ui &ui, uint32_t c) { look(ui, [c](SubtitleLook &s) { s.box_colour = c; }); });
        rows_->add<Slider>(tr("Transparency"), 0, 100, 10, static_cast<float>(l.box_transparency), [this](Ui &ui, float v) {
                  look(ui, [v](SubtitleLook &s) { s.box_transparency = static_cast<int>(std::lround(v)); });
              }).set_format([](float v) { return v >= 100 ? tr("None") : percent(v); });

        build_clock();

        // This panel's own tabs (not in the reset below: it names the bar, subtitles and clock).
        section(tr("MENU"));
        rows_->add<ui::CachedChoice>(tr("Tabs"), std::vector<std::string>{tr("Text"), tr("Icons"), tr("Icons and text")},
                                     screen_.panel_tabs(), [this](Ui &ui, int i) { screen_.set_panel_tabs(ui, i); });

        // How the player closes (not in the reset either).
        section(tr("BACK BUTTON"));
        rows_->add<Toggle>(tr("Press twice to close"), screen_.double_back(), [this](Ui &, bool on) {
                 screen_.set_double_back(on);
             }).set_description(tr("The first press asks, so a stray one does not stop the video"));

        // The looks back to the defaults, after a question (the dialog goes before its handler runs,
        // so the rebuilt rows keep the focus on this one).
        section(tr("RESET"));
        rows_->add<ValueRow>(tr("Reset to defaults"), tr("Control bar, subtitles and clock"), [this](Ui &ui) {
            auto d = std::make_unique<Dialog>(tr("Reset to defaults"),
                                              tr("The control bar, the subtitles and the clock go back to how they first looked."));
            d->add_button(tr("Reset"), [this](Ui &u) {
                screen_.reset_player_look(u);
                refresh(u);
                u.toast(tr("Control bar, subtitles and clock reset"));
            });
            d->add_button(tr("Cancel"));
            vplayer::ui::show_dialog(ui, std::move(d));
        });
    }

    // The clock in a corner over the video: on or off, where, and how it looks (the subtitles'
    // choices). It stays put: the control bar and this panel are drawn over it.
    void build_clock() {
        const ClockLook &c = screen_.clock_look();
        section(tr("CLOCK"));
        rows_->add<Toggle>(tr("Show"), c.show, [this](Ui &, bool on) { clock([on](ClockLook &k) { k.show = on; }); });
        rows_->add<ui::CachedChoice>(tr("Corner"), std::vector<std::string>{tr("Top left"), tr("Top right"), tr("Bottom left"), tr("Bottom right")},
                           c.corner, [this](Ui &, int i) { clock([i](ClockLook &k) { k.corner = i; }); });
        std::vector<std::string> distances;
        for (const int px : clock_margins()) distances.push_back(std::to_string(px) + " px");
        rows_->add<ui::CachedChoice>(tr("Horizontal distance"), distances, clock_margin_index(c.margin_x), [this](Ui &, int i) {
            clock([i](ClockLook &k) { k.margin_x = clock_margins()[static_cast<size_t>(i)]; });
        });
        rows_->add<ui::CachedChoice>(tr("Vertical distance"), distances, clock_margin_index(c.margin_y), [this](Ui &, int i) {
            clock([i](ClockLook &k) { k.margin_y = clock_margins()[static_cast<size_t>(i)]; });
        });
        rows_->add<ui::CachedChoice>(tr("Size"), std::vector<std::string>{"XS", "S", "M", "L", "XL"}, c.size,
                           [this](Ui &, int i) { clock([i](ClockLook &k) { k.size = i; }); });
        rows_->add<ui::CachedChoice>(tr("Format"), std::vector<std::string>{"HH:MM", "H:MM"}, c.leading_zero ? 0 : 1,
                           [this](Ui &, int i) { clock([i](ClockLook &k) { k.leading_zero = i == 0; }); });
        rows_->add<Toggle>(tr("AM/PM"), c.ampm, [this](Ui &, bool on) { clock([on](ClockLook &k) { k.ampm = on; }); })
            .set_description(tr("12-hour time"));
        rows_->add<SubtitleColourChoice>(tr("Colour"), c.colour,
                                 [this](Ui &, uint32_t v) { clock([v](ClockLook &k) { k.colour = v; }); });
        rows_->add<Slider>(tr("Transparency"), 0, 90, 10, static_cast<float>(c.transparency), [this](Ui &, float v) {
                  clock([v](ClockLook &k) { k.transparency = static_cast<int>(std::lround(v)); });
              }).set_format(percent);

        section(tr("CLOCK OUTLINE"));
        rows_->add<ui::CachedChoice>(tr("Width"), std::vector<std::string>{tr("None"), tr("Thin"), tr("Normal"), tr("Thick"), tr("Heavy")}, c.outline,
                           [this](Ui &, int i) { clock([i](ClockLook &k) { k.outline = i; }); });
        rows_->add<SubtitleColourChoice>(tr("Colour"), c.outline_colour,
                                 [this](Ui &, uint32_t v) { clock([v](ClockLook &k) { k.outline_colour = v; }); });
        rows_->add<Slider>(tr("Transparency"), 0, 90, 10, static_cast<float>(c.outline_transparency), [this](Ui &, float v) {
                  clock([v](ClockLook &k) { k.outline_transparency = static_cast<int>(std::lround(v)); });
              }).set_format(percent);
    }

    void look(Ui &ui, const std::function<void(SubtitleLook &)> &change) { screen_.change_subtitle_look(ui, change); }
    void clock(const std::function<void(ClockLook &)> &change) { screen_.change_clock_look(change); }
    static std::string percent(float v) { return std::to_string(std::lround(v)) + " %"; }
    static std::string pixels(float v) { return std::to_string(std::lround(v)) + " px"; }

    // The Info tab's rows, label and value: the file's, then the streams' (translated by the engine).
    using Lines = std::vector<std::pair<std::string, std::string>>;
    std::pair<Lines, Lines> info_lines(Playback &p) const {
        Lines file{{tr("Name"), screen_.current().name}};
        if (screen_.current().size > 0) file.emplace_back(tr("Size"), format_bytes(screen_.current().size));
        file.emplace_back(tr("Length"), clock_text(p.length_ms()));
        return {std::move(file), p.info()};
    }

    void build_info(Playback &p) {
        const auto [file, streams] = info_lines(p);
        auto add = [this](const std::pair<std::string, std::string> &line) {
            auto &row = rows_->add<InfoRow>(line.first, line.second);
            row.name = "player.info." + std::to_string(info_rows_.size());
            info_rows_.push_back(&row);
            info_labels_.push_back(line.first);
        };
        section(tr("FILE"));
        for (const auto &line : file) add(line);
        section(tr("STREAMS"));
        for (const auto &line : streams) add(line);
    }

    // The numbers of the rows shown, changed in place: a rebuild would take the focus from the row it
    // is on and give it back, a flicker every second. The same rows or none: another stream, a length
    // now known, no playback any more.
    void update_info(Ui &ui) {
        Playback *p = screen_.playback();
        if (p == nullptr) return refresh(ui);
        auto [file, streams] = info_lines(*p);
        Lines lines = std::move(file);
        lines.insert(lines.end(), streams.begin(), streams.end());
        bool same = lines.size() == info_rows_.size();
        for (size_t i = 0; same && i < lines.size(); ++i) same = lines[i].first == info_labels_[i];
        if (!same) return refresh(ui);
        for (size_t i = 0; i < lines.size(); ++i)
            if (info_rows_[i]->value() != lines[i].second) info_rows_[i]->set_value(lines[i].second);
    }

    PlayerScreen &screen_;
    ui::SideTabs *tabs_ = nullptr;
    View *strip_ = nullptr;  // the tabs' strip, sized by set_tabs_mode
    int tabs_mode_ = 0;
    ScrollView *scroll_ = nullptr;
    Column *rows_ = nullptr;
    std::vector<View *> bar_rows_;  // the Player tab's control bar rows
    std::vector<ValueRow *> info_rows_;      // the Info tab's rows (update_info), and their labels
    std::vector<std::string> info_labels_;
    int tab_ = 0;
    int moving_ = -1;        // the Queue tab's file being moved
    int queue_focus_ = -1;   // the Queue tab's row to focus once its dialog has gone
    size_t queue_rows_ = 0;  // rows_'s child index of the first file
    float info_s_ = 0;
    Pick audio_pick_, spu_pick_, video_pick_;
    Shown shown_;
    float track_s_ = 0;
};

// ==== PlayerScreen ===================================================================================

PlayerScreen::PlayerScreen(Services &services, Navigator &nav, Opener open, std::vector<platform::FileEntry> queue,
                           size_t index)
    : Screen("player"), s_(services), nav_(nav), open_(std::move(open)), queue_(std::move(queue), index) {
    set_background(render::kBlack);
    video_ = &add<VideoView>(nullptr);
    video_->name = "player.video";

    // Audio files: the album's cover (or a music note) where the picture would be.
    art_ = &add<ImageView>("");
    art_->set_size(520, 520);
    art_->set_fit(ImageFit::Contain);
    art_->set_align(Align::Center, Align::Center);
    art_->set_visible(false);

    subs_ = &add<FontedSubtitleView>();
    subs_->name = "player.subtitles";
    subs_->set_visible(false);
    subs_->set_provider([this] {
        return playback_ && !closing_ ? playback_->subtitle_cues() : wnk::media::SubtitleView::Cues{};
    });
    subs_->set_clock([this] {
        return playback_ ? (playback_->time_ms() - settings_.subtitle_delay_ms) * 1000 : int64_t{0};
    });
    subs2_ = &add<FontedSubtitleView>();
    subs2_->name = "player.subtitles2";
    subs2_->set_visible(false);
    subs2_->set_provider([this] {
        wnk::media::SubtitleView::Cues out;
        if (!playback_ || closing_ || second_.empty()) return out;
        for (const size_t i : cues_at(second_, playback_->time_ms() - settings_.subtitle_delay_ms)) out.push_back(second_cues_[i]);
        return out;
    });
    subs2_->set_clock([this] {
        return playback_ ? (playback_->time_ms() - settings_.subtitle_delay_ms) * 1000 : int64_t{0};
    });

    catcher_ = &add<View>();
    catcher_->set_focusable(true);
    catcher_->set_focus_ring(false);
    catcher_->set_size(1, 1);
    catcher_->set_align(Align::Start, Align::Start);
    catcher_->name = "player.catcher";
    // Only while the controls are hidden (show_controls/hide_controls): with them showing, Left from
    // the leftmost button found it in its corner, and the ring flew there.
    catcher_->set_enabled(false);

    spinner_ = &add<Spinner>(72);

    // The clock in a corner (the panel's Player tab), on or off: under the controls and the panel,
    // which cover it while they show.
    clock_view_ = &add<ClockView>(s_.ctx->launch().app_dir + "/fonts/Inter-SemiBold.ttf");
    clock_view_->name = "player.clock";

    teletext_box_ = &add<View>();
    teletext_box_->set_padding(Insets{ui::metric::screen_x, ui::metric::screen_y, ui::metric::screen_x, ui::metric::screen_y});
    teletext_label_ = &teletext_box_->add<Label>("");
    teletext_label_->set_align(Align::Start, Align::Start);
    teletext_label_->set_background(kPanel, 22);
    teletext_label_->set_padding(Insets::xy(24, 10));
    teletext_box_->set_visible(false);

    overlay_ = &add<View>();
    overlay_->set_padding(Insets{ui::metric::screen_x, ui::metric::screen_y, ui::metric::screen_x, ui::metric::screen_y});

    // ---- top: title, format (no Back button: the remote's Back leaves, as in other TV players) ----
    auto &top = overlay_->add<Row>(20);
    top_row_ = &top;
    top.set_align(Align::Stretch, Align::Start);
    top.set_height(Dim::fixed(96));
    auto &titles = top.add<Column>(2);
    titles_box_ = &titles;
    titles.set_align(Align::Start, Align::Center);
    titles.set_background(kPanel, 22);
    titles.set_padding(Insets::xy(30, 12));
    title_ = &titles.add<Label>("");
    title_->set_font_size(38);
    title_->set_bold(true);
    subtitle_ = &titles.add<Label>("");
    subtitle_->set_font_size(23);
    subtitle_->set_color(col::text_soft);
    top.add<View>().set_width(Dim::fill());
    format_ = &top.add<ui::Chip>("", kPanel, 22);
    format_->set_align(Align::End, Align::Center);
    format_->set_visible(false);

    // ---- bottom: the floating control bar ----
    auto &panel = overlay_->add<Column>(22);
    bar_ = &panel;
    panel.set_align(Align::Stretch, Align::End);
    panel.set_background(kPanel, 32);
    panel.set_padding(Insets{40, 24, 40, 24});

    auto &info_row = panel.add<Row>(16);
    chapter_ = &info_row.add<Label>("");
    chapter_->set_font_size(28);
    chapter_->set_bold(true);
    chapter_->set_color(col::text_soft);
    info_row.add<View>().set_width(Dim::fill());
    button_hint_ = &info_row.add<Label>("");
    button_hint_->set_font_size(26);
    button_hint_->set_bold(true);
    info_row.add<View>().set_width(Dim::fill());
    ends_ = &info_row.add<Label>("");
    ends_->set_font_size(28);
    ends_->set_color(col::text_soft);

    auto &seek_row = panel.add<Row>(24);
    time_ = &seek_row.add<Label>("0:00");
    time_->set_font_size(34);
    time_->set_bold(true);
    time_->set_align(Align::Start, Align::Center);
    seek_ = &seek_row.add<SeekBar>(*this);
    seek_->set_width(Dim::fill());
    seek_->set_align(Align::Stretch, Align::Center);
    seek_->name = "player.seek";
    length_ = &seek_row.add<Label>("");
    length_->set_font_size(34);
    length_->set_bold(true);
    length_->set_color(col::text_soft);
    length_->set_align(Align::End, Align::Center);

    auto &buttons = panel.add<Row>(20);
    buttons_ = &buttons;
    auto round = [this](Row &row, const char *icon, const std::string &label, ClickHandler h) -> View & {
        auto &b = row.add<ui::IconButton>(ui::icon(icon), label, std::move(h), 88);
        b.set_background(kButton, 44);
        b.set_align(Align::Start, Align::Center);
        round_btns_.push_back(&b);
        return b;
    };
    auto &left = buttons.add<Row>(16);
    left.set_width(Dim::fill());
    prev_btn_ = &round(left, "prev", tr("Previous file"), [this](Ui &u) { go_to(u, -1); });
    next_btn_ = &round(left, "next", tr("Next file"), [this](Ui &u) { go_to(u, +1); });

    auto &center = buttons.add<Row>(20);
    back10_btn_ = &round(center, "back10", tr("Back 10 seconds"), [this](Ui &u) { skip(u, -kSkipMs); });
    play_ = &center.add<PlayPauseButton>(*this);
    play_->set_align(Align::Start, Align::Center);
    play_->name = "player.play";
    fwd10_btn_ = &round(center, "fwd10", tr("Forward 10 seconds"), [this](Ui &u) { skip(u, kSkipMs); });

    auto &right = buttons.add<Row>(16);
    right.set_width(Dim::fill());
    right.set_justify(Align::End);
    round(right, "audio", tr("Audio"), [this](Ui &u) { open_panel(u, PlayerPanel::TabAudio); }).name = "player.audio";
    round(right, "captions", tr("Subtitles"), [this](Ui &u) { open_panel(u, PlayerPanel::TabSubtitles); }).name = "player.subs";
    speed_btn_ = &right.add<PillButton>("1×", tr("Speed"), [this](Ui &u) { open_panel(u, PlayerPanel::TabPlayback); });
    speed_btn_->set_align(Align::Start, Align::Center);
    round(right, "aspect", tr("Picture"), [this](Ui &u) { open_panel(u, PlayerPanel::TabVideo); }).name = "player.picture";
    pip_btn_ = static_cast<ui::IconButton *>(&round(right, "pip", tr("Picture in picture"), [this](Ui &u) { enter_pip(u); }));
    pip_btn_->name = "player.pip";
    round(right, "more", tr("More"), [this](Ui &u) { open_panel(u, PlayerPanel::TabInfo); }).name = "player.more";

    // ---- the side panel (hidden until opened) ----
    auto &holder = add<View>();  // the panel floats with the screen margin around it
    holder.set_padding(Insets::all(ui::metric::screen_y));
    panel_ = &holder.add<PlayerPanel>(*this);
    panel_->set_visible(false);
    panel_->name = "player.panel";

    // Picture in picture: the whole-screen and close buttons in the box's top corners, and play in its
    // middle while paused (pip_pointer: the pointer only, the remote is the app below's there). Their round
    // backing is in the pictures, whatever the theme (a glass one's buttons are all but clear over a video);
    // the focus's colour under it on the one under the pointer.
    pip_full_ = &add<ImageView>(ui::icon("pip-full"));
    pip_close_ = &add<ImageView>(ui::icon("pip-close"));
    pip_play_ = &add<ImageView>(ui::icon("pip-play"));
    for (ImageView *b : {pip_full_, pip_close_, pip_play_}) {
        const float size = b == pip_play_ ? kPipPlay : kPipButton;
        b->set_fit(ImageFit::Contain);
        b->set_size(size, size);
        b->set_align(Align::Start, Align::Start);
        b->set_visible(false);
    }

    // Over everything: a black screen once a player another app started is left (close()).
    leave_cover_ = &add<ui::SplashCover>();
    leave_cover_->set_visible(false);

    // The bar's, the subtitles' and the clock's look from the settings (the panel's Player tab).
    if (s_.settings != nullptr) {
        bar_opacity_ = s_.settings->bar_opacity;
        bar_margin_ = s_.settings->bar_margin;
        bar_hide_s_ = s_.settings->bar_hide_s;
        skip_buttons_ = s_.settings->skip_buttons;
        bar_percent_ = s_.settings->bar_scale;
        play_colour_ = s_.settings->play_colour;
        panel_tabs_ = s_.settings->panel_tabs;
        double_back_ = s_.settings->double_back;
        look_ = s_.settings->subtitles;
        clock_ = s_.settings->clock;
        pip_corner_ = s_.settings->pip_corner;
        pip_size_ = s_.settings->pip_size;
    }
    panel_->set_tabs_mode(panel_tabs_);
    apply_bar_look();
    apply_clock_look();
}

void PlayerScreen::apply_bar_look() {
    // The opacity (the panel's Player tab; 100, solid, by default) is the whole bar's, the title box's
    // and the format chip's: background, buttons, icons and text. A view's opacity applies to its own
    // background too, so that is opaque here.
    const Color c{kPanel.r, kPanel.g, kPanel.b, 1.0f};
    titles_box_->set_background(c, 22);
    format_->set_background(c, 11);  // the chip's own radius (size 22)
    const float a = static_cast<float>(std::clamp(bar_opacity_, 40, 100)) / 100.0f;
    for (View *v : {static_cast<View *>(bar_), titles_box_, static_cast<View *>(format_)}) v->set_opacity(a);
    // At the bottom edge (0, the default) the bar is a band across the whole screen, its content in the
    // safe margins; further up it floats, rounded, its sides 40 further in than its distance.
    const float m = static_cast<float>(std::clamp(bar_margin_, 0, 160));
    const bool band = m <= 0;
    const float side = band ? 0 : m + 40;
    overlay_->set_padding(Insets{side, ui::metric::screen_y, side, m});
    top_row_->set_padding(Insets::xy(std::max(0.0f, ui::metric::screen_x - side), 0));
    bar_->set_background(c, band ? 0 : 32);
    // Its size: everything in it scaled together (M, 1, as it always was).
    const float k = bar_scale();
    bar_->set_padding(band ? Insets{ui::metric::screen_x, 36 * k, ui::metric::screen_x, 48 * k}
                           : Insets{40 * k, 24 * k, 40 * k, 24 * k});
    bar_->set_gap(22 * k);
    chapter_->set_font_size(28 * k);
    button_hint_->set_font_size(26 * k);
    ends_->set_font_size(28 * k);
    time_->set_font_size(34 * k);
    length_->set_font_size(34 * k);
    seek_->set_height(Dim::fixed(36 * k));
    seek_->scale = k;
    for (ui::IconButton *b : round_btns_) {
        b->set_button_size(88 * k);
        b->set_background(kButton, 44 * k);
    }
    play_->set_look(k, play_colour_);
    speed_btn_->set_scale(k);
    // The −10 s / +10 s buttons (play stays centred: the rows either side fill the rest).
    back10_btn_->set_visible(skip_buttons_);
    fwd10_btn_->set_visible(skip_buttons_);
}

void PlayerScreen::set_bar_look(int opacity, int margin) {
    if (opacity == bar_opacity_ && margin == bar_margin_) return;
    bar_opacity_ = opacity;
    bar_margin_ = margin;
    bar_dirty_ = true;  // stored when the panel closes (not at every step of a held key)
    apply_bar_look();
}

float PlayerScreen::bar_scale() const { return static_cast<float>(std::clamp(bar_percent_, 50, 100)) / 100.0f; }

float PlayerScreen::bar_top() const {
    // Its parts at 1: the hint row 28, the seek row 36 and the buttons' 120 (play), 22 apart; the
    // padding 36 + 48 as a band, 24 + 24 floating (apply_bar_look).
    const float m = static_cast<float>(std::clamp(bar_margin_, 0, 160));
    return m + (m <= 0 ? 312.0f : 276.0f) * bar_scale();
}

void PlayerScreen::set_bar_percent(int percent) {
    percent = std::clamp(percent, 50, 100);
    if (percent == bar_percent_) return;
    bar_percent_ = percent;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
    apply_bar_look();
    WNK_LOGI(kCat, "control bar size: %d %%", percent);
}

void PlayerScreen::set_bar_hide_s(int seconds) {
    seconds = std::clamp(seconds, 1, 10);
    if (seconds == bar_hide_s_) return;
    bar_hide_s_ = seconds;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
}

void PlayerScreen::set_skip_buttons(bool on) {
    if (on == skip_buttons_) return;
    skip_buttons_ = on;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
    apply_bar_look();
    WNK_LOGI(kCat, "skip buttons: %s", on ? "on" : "off");
}

void PlayerScreen::set_play_colour(int colour) {
    colour = std::clamp(colour, 0, 2);
    if (colour == play_colour_) return;
    play_colour_ = colour;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
    apply_bar_look();
    WNK_LOGI(kCat, "play button colour: %d", colour);
}

void PlayerScreen::set_panel_tabs(Ui &ui, int mode) {
    mode = std::clamp(mode, 0, 2);
    if (mode == panel_tabs_) return;
    panel_tabs_ = mode;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
    panel_->set_tabs_mode(mode);
    if (panel_->visible()) place_beside_panel(ui, true);
    WNK_LOGI(kCat, "panel tabs: %d", mode);
}

void PlayerScreen::set_double_back(bool on) {
    if (on == double_back_) return;
    double_back_ = on;
    back_at_ = -1;
    bar_dirty_ = true;  // stored when the panel closes, with the bar's look
    WNK_LOGI(kCat, "player: double Back %s", on ? "on" : "off");
}

void PlayerScreen::reset_player_look(Ui &ui) {
    const AppSettings defaults;
    bar_opacity_ = defaults.bar_opacity;
    bar_margin_ = defaults.bar_margin;
    bar_hide_s_ = defaults.bar_hide_s;
    skip_buttons_ = defaults.skip_buttons;
    bar_percent_ = defaults.bar_scale;
    play_colour_ = defaults.play_colour;
    look_ = defaults.subtitles;
    clock_ = defaults.clock;
    bar_dirty_ = look_dirty_ = clock_dirty_ = true;
    apply_bar_look();
    apply_subtitle_look(ui);
    apply_clock_look();
    store_player_look();  // at once: the panel may stay open
    WNK_LOGI(kCat, "control bar, subtitle and clock look reset to the defaults");
}

void PlayerScreen::store_player_look() {
    if ((!bar_dirty_ && !look_dirty_ && !clock_dirty_ && !pip_dirty_) || !s_.update_settings) return;
    bar_dirty_ = look_dirty_ = clock_dirty_ = pip_dirty_ = false;
    s_.update_settings([opacity = bar_opacity_, margin = bar_margin_, hide = bar_hide_s_, skip = skip_buttons_,
                        size = bar_percent_, play = play_colour_, tabs = panel_tabs_, back = double_back_,
                        look = look_, clock = clock_, pip_corner = pip_corner_, pip_size = pip_size_](AppSettings &a) {
        a.bar_opacity = opacity;
        a.bar_margin = margin;
        a.bar_hide_s = hide;
        a.skip_buttons = skip;
        a.bar_scale = size;
        a.play_colour = play;
        a.panel_tabs = tabs;
        a.double_back = back;
        a.subtitles = look;
        a.clock = clock;
        a.pip_corner = pip_corner;
        a.pip_size = pip_size;
    });
    if (s_.store_bar_top) s_.store_bar_top(bar_top());
}

void PlayerScreen::change_clock_look(const std::function<void(ClockLook &)> &change) {
    ClockLook c = clock_;
    change(c);
    if (c == clock_) return;
    clock_ = c;
    clock_dirty_ = true;  // stored when the panel closes (not at every step of a held key)
    apply_clock_look();
    static const char *const corners[] = {"top-left", "top-right", "bottom-left", "bottom-right"};
    static const char *const sizes[] = {"XS", "S", "M", "L", "XL"};
    WNK_LOGI(kCat, "clock look: %s, corner %s, distance %d/%d px, size %s, %s%s, colour %06X %d %%, outline %d %06X %d %%",
             c.show ? "on" : "off", corners[std::clamp(c.corner, 0, 3)], c.margin_x, c.margin_y,
             sizes[std::clamp(c.size, 0, 4)], c.leading_zero ? "HH:MM" : "H:MM", c.ampm ? " AM/PM" : "",
             static_cast<unsigned>(c.colour), c.transparency, c.outline, static_cast<unsigned>(c.outline_colour),
             c.outline_transparency);
}

void PlayerScreen::apply_clock_look() {
    clock_view_->set_look(clock_);
    clock_view_->set_visible(clock_.show && !pip_);
}

void PlayerScreen::change_subtitle_look(Ui &ui, const std::function<void(SubtitleLook &)> &change) {
    SubtitleLook look = look_;
    change(look);
    if (look == look_) return;
    look_ = look;
    look_dirty_ = true;  // stored when the panel closes (not at every step of a held key)
    apply_subtitle_look(ui);
}

void PlayerScreen::apply_subtitle_look(Ui &) {
    // The kit's plain text: the fallback when libass is not there (the hardware path draws text with
    // libass in this look; the software path has VLC draw it).
    subs_->set_text_scale(subtitle_scale(look_.size));
    subs_->set_text_style(look_.box() ? wnk::media::SubtitleView::TextStyle::Box
                                      : wnk::media::SubtitleView::TextStyle::Outline);
    subs2_->set_text_scale(subtitle_scale(look_.size));
    subs2_->set_text_style(look_.box() ? wnk::media::SubtitleView::TextStyle::Box
                                       : wnk::media::SubtitleView::TextStyle::Outline);
    if (!playback_) return;
    if (playback_->set_subtitle_look(look_)) subs_track_ = -2;  // the libass track made again with it
    static const char *const positions[] = {"bottom", "top", "left", "right"};
    WNK_LOGI(kCat, "subtitle look: colour %06X transparency %d %%, size %d, outline %d %06X %d %%, box %06X %d %%, %s %d px",
             static_cast<unsigned>(look_.colour), look_.transparency, look_.size, look_.outline,
             static_cast<unsigned>(look_.outline_colour), look_.outline_transparency,
             static_cast<unsigned>(look_.box_colour), look_.box_transparency,
             positions[std::clamp(look_.position, 0, 3)], look_.margin);
}

void PlayerScreen::set_bar_preview(bool on) {
    if (!panel_->visible()) return;
    // Faded in and out as the controls are (update()), not switched: hidden with the panel open, it
    // starts clear, or it would show at once.
    if (on && !overlay_->visible()) {
        overlay_alpha_ = 0;
        overlay_->set_opacity(0);
        overlay_->set_visible(true);
    }
    overlay_target_ = on ? 1 : 0;
    if (on != bar_preview_) {
        bar_preview_ = on;
        WNK_LOGI(kCat, "control bar behind the panel: %s", on ? "shown" : "hidden");
    }
}

PlayerScreen::~PlayerScreen() = default;

void PlayerScreen::on_show(Ui &ui) {
    Screen::on_show(ui);
    if (s_.thumbnails != nullptr) s_.thumbnails->set_paused(true);  // never competes with playback
    wake_ = s_.ctx->keep_screen_on("video playback");
    if (background_) {  // opened again from the rail: the same playback, the controls on it
        background_ = false;
        queue_changed();
        controls_ = false;
        show_controls(ui, true);
        WNK_LOGI(kCat, "music: back in the player");
        return;
    }
    start(ui);
    ui.focus(play_);
    if (pip_) {  // picture in picture from the start: no controls over the app below, not even fading
        hide_controls(ui, "picture in picture");
        overlay_alpha_ = overlay_target_ = 0;
        overlay_->set_opacity(0);
    }
}

void PlayerScreen::on_hide(Ui &ui) {
    Screen::on_hide(ui);
    if (s_.thumbnails != nullptr) s_.thumbnails->set_paused(false);
    ui.set_clear_color(std::nullopt);
    set_toast_span(ui, false);  // the panel may have been open
}

// The subtitles' font (the panel's Player tab), as each file opens and when it is changed: the kit draws
// plain text in its bold (swapped unless it is the interface's own); the TV decoder's path draws text with
// libass in a style naming the text face, attached to the track (update_subtitles); the software path
// gives VLC the file, which its text renderer takes for the next line (libvlc/patches/vlc/0021).
void PlayerScreen::apply_subtitle_font(Ui &ui) {
    const std::string app_dir = s_.ctx->launch().app_dir;
    const auto font = subtitle_font_for(s_.settings != nullptr ? s_.settings->subtitle_font : std::string(), s_.ui_font_in_use, app_dir);
    if (!font.missing.empty()) WNK_LOGW(kCat, "subtitles: font %s is not there: %s instead", font.missing.c_str(), font.name.c_str());
    const FontChoice &ui_font = s_.ui_font_in_use;
    const std::string ui_bold = font_file(app_dir, ui_font.empty() ? kDefaultFontBold : ui_font.bold);
    const std::string bold = font.bold == ui_bold ? std::string() : font.bold;
    subs_->set_font_file(ui, bold);
    subs2_->set_font_file(ui, bold);
    subs_font_ = font.ass_name.empty() ? std::string() : font.text;
    if (playback_ && playback_->set_subtitle_font(font.text, font.ass_name)) subs_track_ = -2;
    WNK_LOGI(kCat, "subtitles: font %s (%s | %s)", font.name.c_str(), font.text.c_str(), font.bold.c_str());
}

std::vector<PlayerScreen::FontOption> PlayerScreen::subtitle_font_options(int *current) const {
    const std::string app_dir = s_.ctx->launch().app_dir;
    const std::string stored = s_.settings != nullptr ? s_.settings->subtitle_font : std::string();
    std::vector<FontOption> out{{tr("As the interface"), kSubtitleFontAsInterface}};
    for (const auto &f : s_.font_families ? s_.font_families() : std::vector<FontFamily>{}) {
        const bool twin = std::any_of(out.begin(), out.end(), [&f](const FontOption &o) { return o.name == f.name; });
        out.push_back({twin ? f.name + " · " + tr("On the TV") : f.name, font_choice_text(font_choice_for(f, app_dir))});
    }
    if (out.size() == 1) out.push_back({kPylonDefaultName, std::string()});
    auto it = std::find_if(out.begin(), out.end(), [&stored](const FontOption &o) { return o.value == stored; });
    if (it == out.end()) {  // a TV font not found yet (or gone): offered as it is
        out.push_back({font_choice_name(app_dir, parse_font_choice(stored)), stored});
        it = out.end() - 1;
    }
    *current = static_cast<int>(it - out.begin());
    return out;
}

void PlayerScreen::change_subtitle_font(Ui &ui, const std::string &value) {
    if (s_.settings != nullptr && s_.settings->subtitle_font == value) return;
    if (s_.update_settings) s_.update_settings([value](AppSettings &a) { a.subtitle_font = value; });
    apply_subtitle_font(ui);
}

void PlayerScreen::start(Ui &ui) {
    if (queue_.empty()) return;
    leave_notice_.clear();  // an earlier file's error is not this one's
    const auto &e = queue_.current();
    playback_ = open_(e, software_, settings_.effects());
    if (!playback_) {
        ui.toast(tr("Cannot open {name}", {{"name", e.name}}));
        return;
    }
    ++opened_;  // a sidecar search still running is for the previous file
    // The hardware path draws on the TV's video plane under the UI: clear to transparent there.
    const bool plane = playback_->video_plane();
    video_->set_visible(!plane);
    video_->set_sink(plane ? nullptr : playback_->frames());
    subs_->set_visible(plane);
    subs_->clear_ass_track();
    apply_subtitle_font(ui);
    if (second_for_ != e.path) clear_second_subtitle();  // another video (a reopen keeps it)
    // Teletext: shown again after a reopen of this file; another file starts without.
    teletext_pending_ = reopen_ && teletext_ > 0 ? teletext_ : reopen_ ? teletext_pending_ : 0;
    teletext_ = 0;
    teletext_box_->set_visible(false);
    if (added_audio_for_ != e.path) {  // another video: its own sound only
        added_audio_.clear();
        added_audio_name_.clear();
        added_audio_for_.clear();
    }
    apply_subtitle_look(ui);
    subs_track_ = -2;
    subs_size_ = {0, 0};
    place_picture(ui);  // the background: transparent where the TV's picture shows, or outside the box
    title_->set_text(display_name(e.name));
    const bool audio = e.kind == platform::FileKind::Audio && e.path.find("://") == std::string::npos;
    audio_file_ = audio;
    art_->set_visible(audio && settings_.visual == 0);  // a visualisation shows instead
    pip_btn_->set_visible(can_pip());  // a picture to put in a corner
    if (audio) {
        std::vector<platform::FileEntry> siblings;
        std::string err;
        std::vector<std::string> images;
        if (platform::list_folder(e.path.substr(0, e.path.rfind('/')), &siblings, &err, 500))
            for (const auto &x : siblings)
                if (x.kind == platform::FileKind::Image) images.push_back(x.path);
        const std::string cover = pick_cover(images);
        art_->set_url(cover.empty() ? ui::icon("music") : "file://" + cover);
    }
    format_->set_visible(false);
    if (!reopen_) {  // a new file: no delays, no A-B (a reopened one keeps them)
        settings_.audio_delay_ms = settings_.subtitle_delay_ms = 0;
        settings_.a_ms = settings_.b_ms = -1;
    }
    ended_ = false;
    history_s_ = 0;
    // A resume point (not for the launch parameter "at", which is set already).
    if (start_at_ms_ < 0 && s_.history != nullptr) {
        const int64_t r = s_.history->resume_ms(e.path);
        if (r > 0) {
            start_at_ms_ = r;
            resume_note_ = true;
        }
    }
    applied_ = reported_ = false;
    in_menu_ = menu_skipped_ = false;
    queue_changed();  // the bar's previous/next and "3 of 12"
    WNK_LOGI(kCat, "open %zu/%zu: %s", queue_.index() + 1, queue_.size(), loggable(e.path).c_str());
}

// Where this file stopped, for its resume point and "Continue watching".
void PlayerScreen::remember_position() {
    if (!playback_ || s_.history == nullptr || !reported_ || queue_.empty()) return;
    const auto &e = queue_.current();
    HistoryEntry h;
    h.path = e.path;
    h.name = e.name;
    h.length_ms = playback_->length_ms();
    h.position_ms = ended_ ? h.length_ms : playback_->time_ms();
    h.watched = ended_;
    h.played_at_s = static_cast<int64_t>(std::time(nullptr));
    if (h.length_ms <= 0 && !ended_) return;  // a live stream: nothing to resume
    s_.history->record(h, s_.ctx->pool());
}

void PlayerScreen::take_snapshot(Ui &ui) {
    if (!playback_) return;
    // The first drive that can be written to, in a folder of its own.
    const platform::RemovableVolume *target = nullptr;
    const auto vols = media_volumes();
    for (const auto &v : vols)
        if (!v.read_only) {
            target = &v;
            break;
        }
    if (target == nullptr) {
        ui.toast(tr("Plug in a USB drive that can be written to, for snapshots."));
        return;
    }
    const std::string folder = target->path + "/Pylon snapshots";
    ::mkdir(folder.c_str(), 0755);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", std::localtime(&now));
    const std::string file = folder + "/" + display_name(queue_.current().name) + " " + clock_text(playback_->time_ms()) + " " + stamp + ".png";
    std::string safe = file;
    for (size_t i = folder.size() + 1; i < safe.size(); ++i)
        if (safe[i] == ':' || safe[i] == '/') safe[i] = '.';  // FAT drives refuse ':'
    const bool ok = playback_->snapshot(safe);
    ui.toast(ok ? tr("Snapshot saved in \"Pylon snapshots\" on {drive}", {{"drive", target->name}})
                : tr("The snapshot could not be saved."));
}

void PlayerScreen::restart_file(Ui &ui) {
    if (!playback_) return;
    playback_->seek_ms(0);
    if (s_.history != nullptr && !queue_.empty()) s_.history->restart(queue_.current().path, s_.ctx->pool());
    history_s_ = 0;
    ui.toast(tr("From the beginning."));
}

void PlayerScreen::stop_current() {
    if (!playback_) return;
    remember_position();
    // libVLC's stop is synchronous and can take a moment: do it on a worker. The frame sink stays
    // alive with the video view until both are gone.
    std::shared_ptr<Playback> p(std::move(playback_));
    s_.ctx->pool().submit([p](const wnk::async::CancellationToken &) mutable { p.reset(); });
}

void PlayerScreen::apply_session() {
    // What carries over from the previous file, once this one plays (track lists exist by then).
    applied_ = true;
    if (!queue_.empty()) find_sidecars(queue_.current().path);  // playing: any sign-in has happened
    for (const auto &[path, sub] : given_subtitles_) {
        if (queue_.empty() || path != queue_.current().path) continue;
        const bool ok = playback_->add_subtitle_file(sub);
        WNK_LOGI(kCat, "subtitle file given with it: %s%s", loggable(sub).c_str(), ok ? "" : " (not added)");
    }
    apply_speed();
    playback_->apply_audio_effects(settings_.effects());  // live parts (the rest came with the open)
    if (settings_.deinterlace > 0) playback_->set_deinterlace(kDeinterlace[settings_.deinterlace]);
    if (settings_.adjust.enabled) playback_->set_picture_adjust(settings_.adjust);
    apply_picture();
    // An audio file added to this one: again (selected, so the track chosen before is not restored).
    const bool added = !added_audio_.empty() && !queue_.empty() && added_audio_for_ == queue_.current().path;
    if (added) {
        const bool ok = playback_->add_audio_file(added_audio_);
        WNK_LOGI(kCat, "audio file %s again: %s", added_audio_name_.c_str(), ok ? "added" : "refused");
    }
    if (teletext_pending_ > 0 && playback_->shows_teletext_pages()) {
        const int page = teletext_pending_;
        teletext_pending_ = 0;
        teletext_go(s_.ctx->ui(), page);
        close_panel(s_.ctx->ui());  // the arrows turn the pages, not the panel's rows
        hide_controls(s_.ctx->ui(), "teletext");
        s_.ctx->ui().toast(tr("Teletext: Up and Down turn the page, OK for more, Back closes it."), 4000);
    }
    if (reopen_) {  // the same file again: the viewer's tracks and delays
        const Reopen r = *reopen_;
        reopen_.reset();
        if (!added && r.audio_track >= 0 && r.audio_track != playback_->audio_track()) playback_->set_audio_track(r.audio_track);
        if (r.subtitle_track != playback_->subtitle_track()) playback_->set_subtitle_track(r.subtitle_track);
        if (r.audio_delay_ms != 0) playback_->set_audio_delay_ms(r.audio_delay_ms);
        if (r.subtitle_delay_ms != 0) playback_->set_subtitle_delay_ms(r.subtitle_delay_ms);
    }
}

void PlayerScreen::offer_subtitle_files(Ui &ui, bool second) {
    if (queue_.empty()) return;
    files_beside(ui, platform::FileKind::Subtitle, [this, second](Ui &u, std::vector<std::pair<std::string, std::string>> files) {
        if (second) {  // text files the screen reads itself
            files.erase(std::remove_if(files.begin(), files.end(), [](const auto &f) {
                            const std::string n = lower_ascii(f.first);
                            return !(ends_with(n, ".srt") || ends_with(n, ".vtt") || ends_with(n, ".ass") || ends_with(n, ".ssa"));
                        }),
                        files.end());
        }
        if (files.empty() && !(second && !second_.empty())) {
            u.toast(second ? tr("No SRT, VTT or ASS files in this folder.") : tr("No subtitle files in this folder."));
            return;
        }
        auto d = std::make_unique<Dialog>(second ? tr("Second subtitle") : tr("Load a subtitle file"));
        if (second && !second_.empty())
            d->add_button(tr("Off"), [this](Ui &ui2) {
                clear_second_subtitle();
                if (panel_->visible()) panel_->refresh_rows(ui2);
            });
        for (size_t k = 0; k < files.size() && k < 12; ++k)
            d->add_button(files[k].first, [this, second, file = files[k].second, name = files[k].first](Ui &ui2) {
                if (second) {
                    load_second_subtitle(ui2, file, name);
                    return;
                }
                const bool ok = playback_ && playback_->add_subtitle_file(file);
                ui2.toast(ok ? tr("Loaded {name}", {{"name", name}}) : tr("Could not load {name}", {{"name", name}}));
            });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(u, std::move(d));
    });
}

void PlayerScreen::offer_audio_files(Ui &ui) {
    if (queue_.empty()) return;
    const std::string video = queue_.current().path;
    files_beside(ui, platform::FileKind::Audio, [this, video](Ui &u, std::vector<std::pair<std::string, std::string>> files) {
        // Those named like the video first ("Film.mkv": "Film.de.ac3", "Film commentary.mp3").
        const std::string own = video.find("://") == std::string::npos ? video.substr(video.rfind('/') + 1) : mrl_display_name(video);
        const std::string base = lower_ascii(own.substr(0, own.rfind('.')));
        std::stable_partition(files.begin(), files.end(),
                              [&](const auto &f) { return !base.empty() && lower_ascii(f.first).rfind(base, 0) == 0; });
        if (files.empty()) {
            u.toast(tr("No audio files in this folder."));
            return;
        }
        auto d = std::make_unique<Dialog>(tr("Audio from another file"));
        for (size_t k = 0; k < files.size() && k < 12; ++k)
            d->add_button(files[k].first, [this, file = files[k].second, name = files[k].first](Ui &ui2) {
                if (!playback_ || queue_.empty()) return;
                added_audio_ = file;
                added_audio_name_ = name;
                added_audio_for_ = queue_.current().path;
                if (playback_->video_plane()) {  // the TV decoder takes the file's own audio only
                    WNK_LOGI(kCat, "audio file %s: software path for it", name.c_str());
                    software_ = true;
                    reopen(ui2, tr("Playing in software to add {name}…", {{"name", name}}));
                    return;
                }
                const bool ok = playback_->add_audio_file(file);
                WNK_LOGI(kCat, "audio file %s: %s", name.c_str(), ok ? "added" : "refused");
                if (!ok) {
                    added_audio_.clear();
                    added_audio_name_.clear();
                }
                ui2.toast(ok ? tr("Loaded {name}", {{"name", name}}) : tr("Could not load {name}", {{"name", name}}));
                if (panel_->visible()) panel_->refresh_rows(ui2);
            });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(u, std::move(d));
    });
}

void PlayerScreen::open_teletext(Ui &ui) {
    if (!playback_) return;
    if (!playback_->has_teletext()) {
        ui.toast(tr("This file has no teletext."));
        return;
    }
    if (!playback_->shows_teletext_pages()) {  // the TV decoder: VLC draws the pages in software
        WNK_LOGI(kCat, "teletext: software path for its pages");
        software_ = true;
        teletext_pending_ = 100;  // start() keeps it for the reopened file
        close_panel(ui);
        reopen(ui, tr("Playing in software to show teletext…"));
        return;
    }
    close_panel(ui);
    teletext_go(ui, 100);
    hide_controls(ui, "teletext");
    ui.toast(tr("Teletext: Up and Down turn the page, OK for more, Back closes it."), 4000);
}

void PlayerScreen::close_teletext() {
    if (teletext_ == 0) return;
    teletext_ = 0;
    teletext_box_->set_visible(false);
    if (playback_) playback_->set_teletext_page(0);
    WNK_LOGI(kCat, "teletext: closed");
}

void PlayerScreen::teletext_go(Ui &ui, int page) {
    if (!playback_) return;
    if (page >= 1000) {  // a link of the page shown
        playback_->set_teletext_page(page);
        return;
    }
    if (page > 899) page = 100 + (page - 900);
    if (page < 100) page = 899 - (99 - page);
    teletext_ = page;
    playback_->set_teletext_page(page);
    teletext_label_->set_text(tr("Teletext page {page}", {{"page", std::to_string(page)}}) + "  ·  " +
                              tr("OK for more"));
    teletext_box_->set_visible(true);
    (void)ui;
    WNK_LOGI(kCat, "teletext: page %d", page);
}

bool PlayerScreen::teletext_key(Ui &ui, const input::ActionEvent &e) {
    using input::Action;
    using K = Playback::TeletextKey;
    switch (e.action) {
        case Action::Back:
            if (is_press(e)) close_teletext();
            return true;
        case Action::Up:
        case Action::ChannelUp:
        case Action::Down:
        case Action::ChannelDown:
        case Action::Left:
        case Action::Right:
            if (is_press_or_repeat(e)) {
                const int step = e.action == Action::Up || e.action == Action::ChannelUp       ? 1
                                 : e.action == Action::Down || e.action == Action::ChannelDown ? -1
                                 : e.action == Action::Right                                   ? 10
                                                                                               : -10;
                teletext_go(ui, teletext_ + step);
            }
            return true;
        case Action::Confirm:
            if (is_press(e)) teletext_menu(ui);
            return true;
        case Action::Red:
        case Action::Green:
        case Action::Yellow:
        case Action::Blue:
            if (is_press(e))
                teletext_go(ui, e.action == Action::Red      ? K::TeletextRed
                                : e.action == Action::Green  ? K::TeletextGreen
                                : e.action == Action::Yellow ? K::TeletextYellow
                                                             : K::TeletextBlue);
            return true;
        default: return false;  // playing, pausing, seeking: as without teletext
    }
}

void PlayerScreen::teletext_menu(Ui &ui) {
    using K = Playback::TeletextKey;
    auto d = std::make_unique<Dialog>(tr("Teletext page {page}", {{"page", std::to_string(teletext_)}}));
    d->add_button(tr("Page number"), [this](Ui &u) {
        auto nd = std::make_unique<Dialog>(tr("Page number"), tr("From 100 to 899."));
        auto &field = nd->body().add<TextField>(std::to_string(teletext_));
        auto go = [this](Ui &u2, const std::string &text) {
            int page = 0;
            for (const char c : text) {
                if (c < '0' || c > '9' || page > 899) {
                    page = 0;
                    break;
                }
                page = page * 10 + (c - '0');
            }
            if (page < 100 || page > 899) {
                u2.toast(tr("A page is a number from 100 to 899."));
                return false;
            }
            teletext_go(u2, page);
            return true;
        };
        field.set_on_submit([go](Ui &u2, const std::string &text) {
            if (go(u2, text)) u2.dismiss_dialog(u2.top_dialog());
        });
        nd->add_button(tr("Go"), [go, &field](Ui &u2) { go(u2, field.text()); });
        nd->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(u, std::move(nd));
        u.focus(&field);
    });
    d->add_button(tr("Links"), [this](Ui &u) {  // the coloured links at the page's foot, as the colour keys
        auto ld = std::make_unique<Dialog>(tr("Links"), tr("The coloured links at the foot of the page."));
        ld->set_panel_width(1240);  // five buttons in a row
        ld->add_button(tr("Red"), [this](Ui &u2) { teletext_go(u2, K::TeletextRed); });
        ld->add_button(tr("Green"), [this](Ui &u2) { teletext_go(u2, K::TeletextGreen); });
        ld->add_button(tr("Yellow"), [this](Ui &u2) { teletext_go(u2, K::TeletextYellow); });
        ld->add_button(tr("Blue"), [this](Ui &u2) { teletext_go(u2, K::TeletextBlue); });
        ld->add_button(tr("Index"), [this](Ui &u2) { teletext_go(u2, K::TeletextIndex); });
        vplayer::ui::show_dialog(u, std::move(ld));
    });
    d->add_button(tr("Close"), [this](Ui &) { close_teletext(); });
    vplayer::ui::show_dialog(ui, std::move(d));  // Back: back to the page
}

void PlayerScreen::files_beside(Ui &ui, platform::FileKind kind, FilesShow show) {
    const std::string path = queue_.current().path;
    const uint64_t which = opened_;
    auto shown = [this, which, show = std::move(show)](Ui &u, std::vector<std::pair<std::string, std::string>> files) {
        WNK_LOGI(kCat, "files in the folder: %zu%s", files.size(), which != opened_ || !playback_ ? " (too late)" : "");
        if (which != opened_ || !playback_) return;
        show(u, std::move(files));
    };
    if (path.find("://") == std::string::npos) {  // a drive: quick, here
        std::vector<platform::FileEntry> entries;
        std::string err;
        platform::list_folder(path.substr(0, path.rfind('/')), &entries, &err, 2000);
        std::vector<std::pair<std::string, std::string>> files;
        for (const auto &e : entries)
            if (e.kind == kind && e.path != path) files.emplace_back(e.name, e.path);
        shown(ui, std::move(files));
        return;
    }
    // A share: its folder listed on a worker, subtitle files included (VLC's listing hides them).
    if (s_.vlc == nullptr || mrl_parent(path).empty()) {
        ui.toast(tr("This address has no folder to look in."));
        return;
    }
    ui.toast(kind == platform::FileKind::Audio ? tr("Looking for audio files…") : tr("Looking for subtitle files…"));
    const NetEntry::Kind want = kind == platform::FileKind::Audio ? NetEntry::Kind::Audio : NetEntry::Kind::Subtitle;
    wnk::async::run_then_post<std::vector<std::pair<std::string, std::string>>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [vlc = hold_vlc(s_.vlc), folder = mrl_parent(path), want, path](const wnk::async::CancellationToken &cancel) {
            std::vector<NetEntry> entries;
            std::string err;
            std::vector<std::pair<std::string, std::string>> files;
            if (list_network_folder(vlc.get(), folder, &entries, &err, cancel, false, true))
                for (const auto &e : entries)
                    if (e.kind == want && e.mrl != path) files.emplace_back(mrl_display_name(e.mrl), e.mrl);
            return files;
        },
        [this, shown](std::vector<std::pair<std::string, std::string>> files) { shown(s_.ctx->ui(), std::move(files)); });
}

void PlayerScreen::load_second_subtitle(Ui &ui, const std::string &path, const std::string &name) {
    const std::string encoding = resolve_subtitle_encoding(
        subtitle_encoding(), s_.settings != nullptr ? s_.settings->subtitle_language : std::string(), catalog().locale().language);
    const uint64_t which = opened_;
    ui.toast(tr("Loading {name}", {{"name", name}}));
    wnk::async::run_then_post<std::vector<TextCue>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [path, name, encoding, vlc = hold_vlc(s_.vlc)](const wnk::async::CancellationToken &) {
            constexpr size_t kMax = 16u << 20;  // larger: not a subtitle file
            std::string bytes;
            if (path.find("://") != std::string::npos) {  // a share: through VLC, signed in as for playback
                if (!read_with_vlc(vlc.get(), path, kMax, &bytes)) return std::vector<TextCue>{};
            } else {
                std::ifstream in(path, std::ios::binary);
                if (in) {
                    std::ostringstream ss;
                    ss << in.rdbuf();
                    bytes = ss.str();
                }
                if (bytes.size() > kMax) return std::vector<TextCue>{};
            }
            return parse_text_subtitles(name, is_utf8(bytes) ? bytes : to_utf8(bytes, encoding));
        },
        [this, which, name](std::vector<TextCue> cues) {
            Ui &u = s_.ctx->ui();
            WNK_LOGI(kCat, "second subtitle %s: %zu cues", name.c_str(), cues.size());
            if (which != opened_ || queue_.empty()) return;
            if (cues.empty()) {
                u.toast(tr("Could not load {name}", {{"name", name}}));
                return;
            }
            second_ = std::move(cues);
            second_cues_.clear();
            for (const auto &c : second_) {
                auto cue = std::make_shared<wnk::media::SubtitleCue>();
                cue->start_us = c.start_ms * 1000;
                cue->end_us = c.end_ms * 1000;
                cue->text = c.text;
                second_cues_.push_back(std::move(cue));
            }
            second_name_ = name;
            second_for_ = queue_.current().path;
            subs2_->set_visible(true);
            u.toast(tr("Second subtitle: {name}", {{"name", name}}));
            if (panel_->visible()) panel_->refresh_rows(u);
        });
}

void PlayerScreen::clear_second_subtitle() {
    second_.clear();
    second_cues_.clear();
    second_name_.clear();
    second_for_.clear();
    subs2_->set_visible(false);
}

void PlayerScreen::download_subtitles(Ui &ui) {
    if (!s_.subtitles) {
        ui.toast(tr("Set up subtitle downloads in Settings first (your OpenSubtitles account)."), 5000);
        return;
    }
    // The language: the subtitle language from Settings, else English.
    const auto &langs = languages();
    int at = 0;
    for (size_t i = 0; i < langs.size(); ++i)
        if (s_.settings != nullptr && s_.settings->subtitle_language == langs[i].code) at = static_cast<int>(i);
    std::vector<std::string> names;
    for (const auto &l : langs) names.emplace_back(tr(l.name));
    auto choice = std::make_shared<int>(at);
    auto d = std::make_unique<Dialog>(tr("Download subtitles"),
                                      tr("From OpenSubtitles, for {name}.", {{"name", display_name(queue_.current().name)}}));
    d->body().add<ui::CachedChoice>(tr("Language"), names, at, [choice](Ui &, int i) { *choice = i; });
    d->add_button(tr("Search"), [this, choice](Ui &u) { search_subtitles(u, languages()[static_cast<size_t>(*choice)].code); });
    d->add_button(tr("Cancel"));
    vplayer::ui::show_dialog(ui, std::move(d));
}

void PlayerScreen::search_subtitles(Ui &ui, const std::string &language) {
    if (!s_.subtitles || queue_.empty()) return;
    const auto &e = queue_.current();
    const uint64_t which = opened_;
    ui.toast(tr("Searching OpenSubtitles…"));
    wnk::async::run_then_post<std::pair<std::vector<opensubs::Result>, std::string>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [client = s_.subtitles, path = e.path, query = display_name(e.name), language](const wnk::async::CancellationToken &cancel) {
            // A local file is found by its hash too (an exact match); a share's by its name.
            const auto hash = path.find("://") == std::string::npos ? opensubs::movie_hash(path) : std::nullopt;
            std::pair<std::vector<opensubs::Result>, std::string> r;
            client->search(query, hash.value_or(""), language, &r.first, &r.second, cancel);
            return r;
        },
        [this, which](std::pair<std::vector<opensubs::Result>, std::string> r) {
            Ui &u = s_.ctx->ui();
            if (which != opened_) return;
            if (!r.second.empty()) {
                u.toast(tr("Cannot search: {error}", {{"error", r.second}}), 6000);
                return;
            }
            if (r.first.empty()) {
                u.toast(tr("OpenSubtitles has nothing for this file in that language."), 5000);
                return;
            }
            auto d = std::make_unique<Dialog>(tr("Subtitles found"), tr("Choose one to download and use it."));
            for (size_t k = 0; k < r.first.size() && k < 12; ++k) {
                const auto &x = r.first[k];
                std::string label = x.release.empty() ? x.file_name : x.release;
                if (x.hash_match) label = tr("Exact match · {name}", {{"name", label}});
                if (label.size() > 70) {
                    size_t cut = 67;
                    while (cut > 0 && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;  // not mid-character
                    label = label.substr(0, cut) + "...";
                }
                label += " · " + std::to_string(x.downloads) + (x.hearing_impaired ? " · SDH" : "");
                d->add_button(label, [this, x](Ui &u2) { fetch_subtitle(u2, x); });
            }
            d->add_button(tr("Cancel"));
            vplayer::ui::show_dialog(u, std::move(d));
        });
}

void PlayerScreen::fetch_subtitle(Ui &ui, const opensubs::Result &result) {
    if (!s_.subtitles) return;
    const uint64_t which = opened_;
    ui.toast(tr("Downloading…"));
    struct Got {
        std::string path, error;
        opensubs::Download info;
    };
    wnk::async::run_then_post<Got>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [client = s_.subtitles, dir = s_.subtitles_dir, result](const wnk::async::CancellationToken &cancel) {
            Got g;
            std::string text;
            if (!client->download(result.file_id, &text, &g.info, &g.error, cancel)) return g;
            if (dir.empty()) {
                g.error = tr("no folder to keep it in");
                return g;
            }
            // Kept in the app's own folder, named after the file id (the name is OpenSubtitles').
            std::string name = g.info.file_name.empty() ? result.file_name : g.info.file_name;
            for (auto &c : name)
                if (c == '/' || c == '\\' || c == ':') c = '_';
            if (name.empty() || name.find('.') == std::string::npos) name += ".srt";
            g.path = dir + "/" + std::to_string(result.file_id) + "-" + name;
            std::ofstream f(g.path, std::ios::binary);
            f.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (!f) g.error = tr("could not keep the file");
            return g;
        },
        [this, which](Got g) {
            Ui &u = s_.ctx->ui();
            if (!g.error.empty()) {
                u.toast(tr("Cannot download: {error}", {{"error", g.error}}), 6000);
                return;
            }
            if (which != opened_ || !playback_) return;
            const bool ok = playback_->add_subtitle_file(g.path);
            const std::string loaded =
                g.info.remaining >= 0
                    ? trn("Subtitles loaded · {n} download left today", "Subtitles loaded · {n} downloads left today",
                          g.info.remaining)
                    : tr("Subtitles loaded");
            u.toast(ok ? loaded : tr("Downloaded, but the player could not load it"), 5000);
            WNK_LOGI(kCat, "downloaded subtitles loaded: %s", ok ? "yes" : "no");
        });
}

void PlayerScreen::find_sidecars(const std::string &path) {
    // VLC 3 finds subtitle files beside a video only for local files: on a share, the app lists the
    // folder (a worker: the server may be slow) and adds what goes with the video.
    const uint64_t which = opened_;
    const std::string proto = path.substr(0, path.find("://"));
    static const char *const shares[] = {"smb", "nfs", "ftp", "ftps", "sftp"};
    if (s_.vlc == nullptr || path.find("://") == std::string::npos ||
        std::none_of(std::begin(shares), std::end(shares), [&](const char *p) { return proto == p; }))
        return;
    wnk::async::run_then_post<std::vector<std::string>>(
        s_.ctx->pool(), s_.ctx->dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
        [vlc = hold_vlc(s_.vlc), path](const wnk::async::CancellationToken &cancel) {
            return find_sidecar_subtitles(vlc.get(), path, cancel);
        },
        [this, which](std::vector<std::string> subs) {
            if (which != opened_ || !playback_) return;  // another file meanwhile
            for (const auto &s : subs) {
                const bool ok = playback_->add_subtitle_file(s);
                WNK_LOGI(kCat, "subtitle file beside it: %s%s", mrl_display_name(s).c_str(), ok ? "" : " (not added yet)");
            }
        });
}

void PlayerScreen::apply_effects(Ui &ui) {
    (void)ui;
    art_->set_visible(audio_file_ && settings_.visual == 0);
    if (!playback_ || playback_->apply_audio_effects(settings_.effects())) {
        effects_wait_s_ = 0;
        return;
    }
    // The engine takes them at open: once the viewer stops changing them (stepping the volume from
    // 100 to 200 % would otherwise reopen the file four times).
    effects_wait_s_ = 0.7f;
}

void PlayerScreen::reopen_for_effects(Ui &ui) {
    if (!playback_ || playback_->apply_audio_effects(settings_.effects())) return;
    reopen(ui, tr("Applying the audio effects…"));
}

void PlayerScreen::reopen(Ui &ui, const std::string &notice) {
    if (!playback_) return;
    start_at_ms_ = playback_->time_ms();
    reopen_ = Reopen{playback_->audio_track(), playback_->subtitle_track(), settings_.audio_delay_ms,
                     settings_.subtitle_delay_ms};
    if (!notice.empty()) ui.toast(notice);
    stop_current();
    start(ui);
    if (!playback_) reopen_.reset();
}

void PlayerScreen::change_subtitle_encoding(const std::string &name) {
    if (s_.update_settings) s_.update_settings([name](AppSettings &a) { a.subtitle_encoding = name; });
    encoding_wait_s_ = 0.8f;
}

void PlayerScreen::apply_speed() {
    // The choice carries over to the next file; this one may not be able to follow it.
    const bool fixed = playback_ && !playback_->can_change_rate();
    speed_settle_s_ = 1.5f;  // the engine may take a moment, or refuse
    if (playback_ && !fixed) playback_->set_rate(kSpeeds[settings_.speed]);
    speed_btn_->set_text(fixed ? "1×" : kSpeedNames[static_cast<size_t>(settings_.speed)]);
}

void PlayerScreen::go_to(Ui &ui, int delta) {
    const long target = static_cast<long>(queue_.index()) + delta;
    if (target < 0 || target >= static_cast<long>(queue_.size())) {
        ui.toast(delta > 0 ? tr("This is the last file in the folder.") : tr("This is the first file in the folder."));
        return;
    }
    play_at(ui, static_cast<size_t>(target));
    show_controls(ui, false);
}

void PlayerScreen::play_at(Ui &ui, size_t index) {
    if (index >= queue_.size()) return;
    if (background_ && queue_.at(index).kind != platform::FileKind::Audio) {
        ui.toast(tr("The music stopped: next in the queue is a video."));
        close(ui);
        return;
    }
    stop_current();
    reopen_.reset();
    effects_wait_s_ = 0;  // the next file opens with the effects as they are
    encoding_wait_s_ = 0;
    // Another file: its own resume point, not the one this file had yet to reach (the launch
    // parameter "at", a resume point, when it failed or was skipped before its first frame).
    start_at_ms_ = -1;
    resume_note_ = false;
    queue_.go_to(index);
    software_ = false;
    start(ui);
}

void PlayerScreen::shuffle_queue() { queue_.set_shuffle(true, std::random_device{}()); }

void PlayerScreen::queue_changed() {
    // Previous/next only for a queue of several files; at either end of it, greyed out.
    const bool many = queue_.size() > 1;
    prev_btn_->set_visible(many);
    next_btn_->set_visible(many);
    prev_btn_->set_enabled(has_previous());
    next_btn_->set_enabled(has_next());
    if (queue_.empty()) return;
    const std::string &path = queue_.current().path;
    const std::string folder = path.substr(0, path.rfind('/'));
    // The list's name when another app gave one (set_group), else the folder's.
    std::string sub = group_.empty() ? folder.substr(folder.rfind('/') + 1) : group_;
    if (queue_.size() > 1)
        sub = tr("{folder} · {index} of {count}",
                 {{"folder", sub}, {"index", std::to_string(queue_.index() + 1)}, {"count", std::to_string(queue_.size())}});
    subtitle_->set_text(sub);
}

void PlayerScreen::on_descendant_focused(Ui &ui, View *child, View *focused) {
    Screen::on_descendant_focused(ui, child, focused);
    // The hidden controls fade out for a moment, and a pointer resting on one of them focuses it again
    // (the kit hovers what is under a still pointer): the catcher keeps the focus, before the ring can
    // reach that control. Moving the pointer brings the controls back (update()).
    if (!controls_ && child == overlay_ && ui.focus_source() == FocusSource::Pointer) {
        ui.focus(catcher_);
        return;
    }
    if (focused != catcher_) idle_s_ = 0;
}

void PlayerScreen::toggle_pause(Ui &ui) {
    if (!playback_) return;
    const bool pause = playback_->state() != PlayState::Paused;
    playback_->set_pause(pause);
    play_->set_paused(pause);
    show_controls(ui, false);
}

void PlayerScreen::pause_for_background() {
    // Opening too: libVLC holds the pause until the file is open. A stream that cannot pause
    // (live) is stopped by libVLC instead.
    if (!playback_) return;
    const PlayState st = playback_->state();
    if (st != PlayState::Playing && st != PlayState::Opening) return;
    WNK_LOGI(kCat, "paused: the app went to the background");
    playback_->set_pause(true);
    play_->set_paused(true);
}

void PlayerScreen::skip(Ui &ui, int64_t delta_ms) {
    if (!playback_ || !playback_->seekable()) {
        ui.toast(tr("This stream cannot be skipped."));
        return;
    }
    playback_->seek_ms(playback_->time_ms() + delta_ms);
    idle_s_ = 0;
    if (!controls_) show_controls(ui, false);
}

// Where toasts show (toast_place.hpp), with the panel open or not: left of it rather than over its rows.
void PlayerScreen::set_toast_span(Ui &ui, bool panel) {
    const float w = ui.canvas().w;
    const auto span = toast_span_for(s_.toast_place, w, panel ? w - panel_->panel_width() - ui::metric::screen_y : 0);
    ui.set_toast_span(span.left, span.right);
}

void PlayerScreen::open_panel(Ui &ui, int tab) {
    panel_opener_ = ui.focused();
    overlay_->set_visible(false);
    bar_preview_ = false;
    panel_->set_visible(true);
    place_beside_panel(ui, true);
    panel_->show_tab(ui, tab, true);
    controls_ = true;
    catcher_->set_enabled(false);  // the focus is in the panel now
    overlay_target_ = overlay_alpha_ = 1;
}

void PlayerScreen::close_panel(Ui &ui) {
    store_player_look();
    panel_->set_visible(false);
    place_beside_panel(ui, false);
    overlay_->set_visible(true);
    show_controls(ui, false);
    ui.focus(panel_opener_ && panel_opener_ != catcher_ ? panel_opener_ : static_cast<View *>(play_));
    refresh_bar();
}

// The subtitles move into the picture left of the open panel, rather than under it; toasts too, not
// over its rows. Back under the whole picture once it closes.
void PlayerScreen::place_beside_panel(Ui &ui, bool open) {
    subs_->set_translation({open ? -(panel_->panel_width() + ui::metric::screen_y) / 2 : 0, 0});
    set_toast_span(ui, open);
}

void PlayerScreen::refresh_bar() { apply_speed(); }

void PlayerScreen::place_second_subtitle() {
    // On the other side from the first: near the top, or at the bottom when the first is at the top;
    // clear of the controls while they show.
    const bool bar = overlay_->visible() && overlay_alpha_ > 0.5f;
    const float margin = look_.position == SubtitleLook::Top ? std::max(look_.margin / 1080.0f, bar ? 0.28f * bar_scale() : 0.0f)
                                                             : (bar ? 0.70f : 0.80f);
    Rect video = picture_box();
    const auto size = playback_->video_size();
    if (size.first > 0 && size.second > 0) {  // on the picture
        const float scale = std::min(video.w / size.first, video.h / size.second);
        const float w = size.first * scale, h = size.second * scale;
        video = {video.x + (video.w - w) / 2, video.y + (video.h - h) / 2, w, h};
        subs2_->set_video_rect(video);
    }
    // Beside the panel: in the part of the picture left of it, the lines wrapped to that width.
    if (panel_->visible()) {
        const float right = frame().x + frame().w - panel_->panel_width() - ui::metric::screen_y;
        subs2_->set_video_rect({video.x, video.y, std::max(1.0f, right - video.x), video.h});
    } else if (size.first <= 0 || size.second <= 0) {
        subs2_->set_video_rect(video);
    }
    // The view takes at most half the height as its margin: the rest as a move up.
    subs2_->set_bottom_margin(std::min(margin, 0.5f));
    subs2_->set_translation({0, -std::max(0.0f, margin - 0.5f) * video.h});
}

void PlayerScreen::update_subtitles(float dt) {
    // Clear of the controls while they show (not for the side panel): above the bar at the bottom
    // (its top is about 26 % up at size M, scaled with it), below the title line at the top; at the
    // viewer's distance otherwise.
    const bool bar = overlay_->visible() && overlay_alpha_ > 0.5f;
    const float room = !bar ? 0 : look_.position == SubtitleLook::Bottom ? 0.28f * bar_scale() : look_.position == SubtitleLook::Top ? 0.14f : 0;
    subs_->set_bottom_margin(std::max(look_.margin / 1080.0f, look_.position == SubtitleLook::Bottom ? room : 0));
    // Text drawn by libass takes the margin from its header: made again with it.
    if (playback_->set_subtitle_lift(room)) subs_track_ = -2;

    // The picture's rectangle on screen (the TV fits it into the whole screen), so subtitles sit on
    // the picture and styled ASS scales with it.
    const auto size = playback_->video_size();
    if (size != subs_size_ && size.first > 0 && size.second > 0) {
        subs_size_ = size;
        const Rect f = picture_box();
        const float scale = std::min(f.w / size.first, f.h / size.second);
        const float w = size.first * scale, h = size.second * scale;
        subs_->set_video_rect({f.x + (f.w - w) / 2, f.y + (f.h - h) / 2, w, h});
        subs_track_ = -2;  // styled ASS needs the size too
    }

    // Styled ASS/SSA through libass when the selected track has a script header. The header comes
    // with the stream, a moment after the track is chosen: plain text shows until then.
    const int track = playback_->subtitle_track();
    if (track != subs_track_) {
        subs_track_ = track;
        subs_ass_done_ = false;
        subs_retry_s_ = 0;
        subs_->clear_ass_track();
    }
    if (subs_ass_done_ || track < 0) return;
    subs_retry_s_ -= dt;
    if (subs_retry_s_ > 0) return;
    subs_retry_s_ = 0.5f;
    const std::string header = playback_->subtitle_ass_header();
    if (header.empty()) return;
    subs_ass_done_ = true;
    const std::string font = s_.ctx->launch().app_dir + "/" + kDefaultFontRegular;
    auto fonts = playback_->subtitle_fonts();
    const size_t attached = fonts.size();
    // The subtitles' own font, which the style made for text subtitles names (apply_subtitle_font).
    if (!subs_font_.empty()) {
        static std::map<std::string, std::shared_ptr<const std::vector<uint8_t>>> read;  // kept: a few hundred kB each
        auto &data = read[subs_font_];
        if (!data) {
            std::ifstream in(subs_font_, std::ios::binary);
            data = std::make_shared<const std::vector<uint8_t>>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        if (!data->empty()) fonts.push_back({subs_font_.substr(subs_font_.find_last_of('/') + 1), data});
    }
    for (auto &f : fallback_fonts(s_.ctx->launch().app_dir + "/fonts")) fonts.push_back(std::move(f));
    const bool styled = subs_->set_ass_track(header, fonts, font, size.first > 0 ? size.first : 1920,
                                             size.second > 0 ? size.second : 1080);
    WNK_LOGI(kCat, "subtitles: track %d, ASS %s, %zu attached font(s)", track, styled ? "styled by libass" : "as plain text",
             attached);
}

void PlayerScreen::show_controls(Ui &ui, bool focus_play) {
    if (background_) return;  // out of the screens: nothing to focus
    if (pip_) return;         // in the picture-in-picture box: the app below has the remote
    idle_s_ = 0;
    overlay_target_ = 1;
    if (!controls_) {
        controls_ = true;
        ui.focus(focus_play ? static_cast<View *>(play_) : static_cast<View *>(seek_));
        catcher_->set_enabled(false);
    }
}

void PlayerScreen::hide_controls(Ui &ui, const char *why) {
    if (background_ || !controls_ || panel_->visible()) return;
    controls_ = false;
    overlay_target_ = 0;
    // The catcher sits in the top-left corner: without a snap the ring would fly there as it fades.
    catcher_->set_enabled(true);
    ui.snap_focus_ring();
    ui.focus(catcher_);
    WNK_LOGI(kCat, "player controls hidden by %s", why);
}

void PlayerScreen::close(Ui &ui) {
    if (closing_) return;
    closing_ = true;
    wake_.release();
    store_player_look();  // left with the panel open (Stop)
    if (on_leave_) {
        // Started by another app: the app quits once the playback is released and the history
        // stored (the hook orders that). A black screen shows meanwhile, as when the app started:
        // opaque, over the TV decoder's plane too, and it takes the keys pressed until the app is gone.
        // Not in the picture-in-picture box: there the app below stays in sight, the window empty.
        remember_position();
        auto held = std::make_shared<std::shared_ptr<Playback>>(std::move(playback_));
        for (View *v : {static_cast<View *>(video_), static_cast<View *>(art_), static_cast<View *>(subs_),
                        static_cast<View *>(spinner_), static_cast<View *>(clock_view_), teletext_box_, overlay_,
                        static_cast<View *>(panel_), static_cast<View *>(pip_full_), static_cast<View *>(pip_close_),
                        static_cast<View *>(pip_play_)})
            v->set_visible(false);
        if (!pip_) {
            set_background(render::kBlack);
            ui.set_clear_color(render::kBlack);
            leave_cover_->set_visible(true);
            ui.focus(leave_cover_);
        }
        LeaveHook hook = std::move(on_leave_);
        on_leave_ = nullptr;
        hook(ui, [held] { held->reset(); }, leave_notice_);
        return;
    }
    stop_current();
    if (background_) {  // not on the navigator: the app lets the screen go
        WNK_LOGI(kCat, "music: stopped in the background");
        if (s_.background_closed) s_.background_closed(ui);
        return;
    }
    nav_.pop(ui);
}

void PlayerScreen::ended(Ui &ui) {
    if (settings_.sleep == 6) {  // "End of this file"
        ui.toast(tr("Sleep timer: stopped at the end of the file."));
        close(ui);
        return;
    }
    if (settings_.repeat == 1) {
        stop_current();
        start(ui);
        return;
    }
    if (has_next() && (settings_.autoplay || settings_.repeat == 2)) {
        go_to(ui, +1);
        return;
    }
    if (settings_.repeat == 2 && queue_.size() > 1) {
        stop_current();
        queue_.go_to(0);
        start(ui);
        return;
    }
    close(ui);
}

void PlayerScreen::apply_picture() {
    const float zoom = settings_.zoom / 100.0f, crop = crop_ratio(settings_.crop);
    video_->set_aspect(settings_.aspect);
    video_->set_zoom(zoom);
    video_->set_crop(crop);
    video_->set_transform(settings_.rotate, settings_.mirror);
    if (playback_) playback_->set_picture_area(static_cast<int>(settings_.aspect), zoom, crop);
}

void PlayerScreen::enable_pip(PipHook on_change) {
    pip_ = true;
    on_pip_ = std::move(on_change);
    on_pip_(true, pip_box());
}

bool PlayerScreen::can_pip() const {
    return !audio_file_ && (pip_enabled() ? !pip_ : static_cast<bool>(s_.enter_pip));
}

void PlayerScreen::enter_pip(Ui &ui) {
    if (!can_pip()) return;
    if (pip_enabled()) set_pip(ui, true);  // the whole screen after a click in the box
    else s_.enter_pip(ui);
}

void PlayerScreen::start_pip(Ui &ui, PipHook on_change) {
    on_pip_ = std::move(on_change);
    set_pip(ui, true);
}

Rect PlayerScreen::pip_box() const { return vplayer::pip::box(pip_corner_, pip_size_); }

void PlayerScreen::set_pip_place(int corner, int size) {
    if (corner == pip_corner_ && size == pip_size_) return;
    pip_corner_ = corner;
    pip_size_ = size;
    pip_dirty_ = true;  // stored when the panel closes
    const Rect b = pip_box();
    WNK_LOGI(kCat, "picture in picture: the box at %.0f,%.0f %.0fx%.0f", b.x, b.y, b.w, b.h);
}

void PlayerScreen::set_pip(Ui &ui, bool in_box) {
    if (!pip_enabled() || in_box == pip_) return;
    WNK_LOGI(kCat, "picture in picture: %s", in_box ? "back to the box" : "the whole screen");
    if (in_box) {
        if (panel_->visible()) close_panel(ui);  // stores a corner or size just picked
        hide_controls(ui, "picture in picture");
        overlay_alpha_ = overlay_target_ = 0;
        overlay_->set_opacity(0);
    }
    pip_ = in_box;
    show_pip_buttons(false);
    place_picture(ui);
    if (on_pip_(in_box, pip_box()) && playback_ && playback_->video_plane()) {
        reopen(ui, std::string());  // plays, paused or not
    } else if (!in_box && pip_paused_ && playback_) {
        playback_->set_pause(false);
        play_->set_paused(false);
    }
    pip_paused_ = pip_taken_ = false;
    pip_btn_->set_visible(can_pip());
    if (!in_box) show_controls(ui, true);  // the player is the viewer's again: its controls say so
}

void PlayerScreen::pip_media_change(bool taken, bool picture) {
    if (!pip_ || !playback_) return;
    if (!taken) {  // the other app stopped: the TV gave them back to this pipeline, paused
        WNK_LOGI(kCat, "picture in picture: the %s came back", picture ? "picture and the sound" : "sound");
        pip_taken_ = false;
        if (picture && playback_->video_plane()) video_->set_visible(false);  // its frame instead of black
        return;
    }
    const PlayState st = playback_->state();
    const bool pause = st == PlayState::Playing || st == PlayState::Opening;
    WNK_LOGI(kCat, "picture in picture: another app took the %s%s", picture ? "picture and the sound" : "sound",
             pause ? ": paused" : "");
    // Its video would show through the box: the software view, empty, is black there until the whole screen
    // opens the picture again (start() hides it).
    if (picture && playback_->video_plane()) video_->set_visible(true);
    pip_taken_ = true;  // paused or not, Pylon's pipeline lost them
    if (!pause) return;
    playback_->set_pause(true);
    play_->set_paused(true);
    pip_paused_ = true;
    pip_play_->set_visible(pip_close_->visible());  // the buttons show: play with them
}

void PlayerScreen::show_pip_buttons(bool on) {
    pip_buttons_s_ = on ? 3 : 0;
    pip_full_->set_visible(on);
    pip_close_->set_visible(on);
    pip_play_->set_visible(on && paused());
    if (on) return;
    for (ImageView *b : {pip_full_, pip_close_, pip_play_}) b->set_background(std::nullopt);
}

void PlayerScreen::place_picture(Ui &ui) {
    if (pip_) {
        const Rect b = pip_box();
        video_->set_size(b.w, b.h).set_align(Align::Start, Align::Start);
        video_->set_translation({b.x, b.y});
        pip_full_->set_translation({b.x + kPipInset, b.y + kPipInset});
        pip_close_->set_translation({b.x + b.w - kPipButton - kPipInset, b.y + kPipInset});
        pip_play_->set_translation({b.x + (b.w - kPipPlay) / 2, b.y + (b.h - kPipPlay) / 2});
    } else {
        video_->set_width(Dim::automatic()).set_height(Dim::automatic()).set_align(Align::Stretch, Align::Stretch);
        video_->set_translation({0, 0});
    }
    const bool plane = playback_ && playback_->video_plane();
    set_background(plane || pip_ ? std::nullopt : std::optional<Color>(render::kBlack));
    ui.set_clear_color(plane || pip_ ? std::optional<Color>(render::kTransparent) : std::nullopt);
    if (playback_) playback_->set_picture_box(pip_ ? pip_box() : Rect{0, 0, 1920, 1080});
    subs_size_ = {0, 0};  // the subtitles' rectangle again (update_subtitles)
    clock_view_->set_visible(clock_.show && !pip_);
}

Rect PlayerScreen::picture_box() const { return pip_ ? pip_box() : frame(); }

void PlayerScreen::pip_pointer(Ui &ui, const input::PointerEvent &e, wnk::Point at) {
    using T = input::PointerEvent::Type;
    if (!pip_ || closing_ || !pip_box().contains(at)) return;  // a desktop gives every click: those go nowhere
    if (e.type == T::Move || e.type == T::Press) show_pip_buttons(true);
    const bool on_full = pip_full_->screen_rect().contains(at), on_close = pip_close_->screen_rect().contains(at),
               on_play = pip_play_->visible() && pip_play_->screen_rect().contains(at);
    if (e.type == T::Move || e.type == T::Press) {  // the button under the pointer: the focus's colour under it
        pip_full_->set_background(on_full ? std::optional<Color>(col::focus) : std::nullopt, kPipButton / 2);
        pip_close_->set_background(on_close ? std::optional<Color>(col::focus) : std::nullopt, kPipButton / 2);
        pip_play_->set_background(on_play ? std::optional<Color>(col::focus) : std::nullopt, kPipPlay / 2);
    }
    if ((e.type != T::Press && e.type != T::Release) || e.button != 1) return;
    WNK_LOGI(kCat, "picture in picture: %s at %.0f,%.0f%s", e.type == T::Press ? "press" : "release", at.x, at.y,
             on_full ? " (whole screen)" : on_close ? " (close)" : on_play ? " (play)" : "");
    if (e.type != T::Release) return;
    if (on_full) {
        set_pip(ui, false);
    } else if (on_close) {
        close(ui);
    } else if (on_play && playback_) {
        if (pip_taken_) {  // the TV refuses a box even a new pipeline while the other app plays
            ui.toast(tr("Another app is playing. Stop it, or open the whole screen."));
            return;
        }
        pip_paused_ = false;
        pip_play_->set_visible(false);
        pip_play_->set_background(std::nullopt);
        playback_->set_pause(false);
        play_->set_paused(false);
    }
}

// One Back per layer, as in other TV players: the side panel closes, then the controls hide, then the
// player leaves. Not in a disc menu: there the first Back brings the controls (on_action) and the next
// one leaves, or Back would only show and hide them.
bool PlayerScreen::on_back(Ui &ui) {
    if (panel_->visible()) {
        back_at_ = -1;
        close_panel(ui);
        return true;
    }
    if (controls_ && !in_menu_) {
        back_at_ = -1;
        hide_controls(ui, "Back");
        return true;
    }
    if (can_play_in_background()) {
        to_background(ui);
        return true;
    }
    // Closing takes a second Back, as leaving the app does (a stray press would end the film); the first
    // one says so. Unless turned off (the panel's Player tab). The Ui's clock: on_back gets no event time.
    const double now = ui.now_ms();
    if (double_back_ && (back_at_ < 0 || now - back_at_ > vplayer::ui::kDoubleBackMs)) {
        back_at_ = now;
        WNK_LOGI(kCat, "player: Back once, asking for a second Back");
        ui.toast(on_leave_ ? tr("Press Back again to exit") : tr("Press Back again to stop playback"),
                 vplayer::ui::kDoubleBackMs);
        return true;
    }
    back_at_ = -1;
    close(ui);
    return true;
}

bool PlayerScreen::can_play_in_background() const {
    if (on_leave_ || closing_ || !playback_ || queue_.empty() || !s_.player_to_background) return false;
    if (queue_.current().kind != platform::FileKind::Audio) return false;
    const PlayState st = playback_->state();
    return st == PlayState::Playing || st == PlayState::Paused || st == PlayState::Opening;
}

void PlayerScreen::to_background(Ui &ui) {
    store_player_look();
    static bool told = false;  // once per session
    if (!told) {
        told = true;
        ui.toast(tr("The music keeps playing. It is in the menu on the left; Stop ends it."), 5000);
    }
    WNK_LOGI(kCat, "music: playing in the background");
    background_ = true;
    s_.player_to_background(ui);  // takes this screen out (on_hide runs)
}

std::string PlayerScreen::now_playing_detail() const {
    if (paused()) return tr("Paused");
    if (queue_.empty()) return {};
    const std::string &path = queue_.current().path;
    const std::string folder = path.substr(0, path.rfind('/'));
    return folder.substr(folder.rfind('/') + 1);
}

bool PlayerScreen::on_action(Ui &ui, const input::ActionEvent &e) {
    using input::Action;
    if (teletext_ > 0 && !controls_ && !panel_->visible() && teletext_key(ui, e)) return true;
    switch (e.action) {
        case Action::Back:
            // In a disc menu, the first Back brings the controls (the panel, leaving).
            if (is_press(e)) {
                if (in_menu_ && !controls_) show_controls(ui, true);
                else on_back(ui);
            }
            return true;
        case Action::Stop:
            if (is_press(e)) close(ui);
            return true;
        case Action::PlayPause:
            if (is_press(e)) toggle_pause(ui);
            return true;
        case Action::Play:
        case Action::Pause:
            if (is_press(e) && playback_ && (playback_->state() == PlayState::Paused) == (e.action == Action::Play))
                toggle_pause(ui);
            return true;
        case Action::Rewind:
        case Action::FastForward:
            if (is_press_or_repeat(e)) skip(ui, e.action == Action::Rewind ? -kJumpMs : kJumpMs);
            return true;
        case Action::ChannelUp:
        case Action::ChannelDown:
            if (is_press(e)) go_to(ui, e.action == Action::ChannelUp ? +1 : -1);
            return true;
        case Action::Red:
        case Action::Green:
        case Action::Yellow:
        case Action::Blue:
            if (is_press(e)) {
                const int tab = e.action == Action::Red      ? PlayerPanel::TabInfo
                                : e.action == Action::Green  ? PlayerPanel::TabPlayback
                                : e.action == Action::Yellow ? PlayerPanel::TabSubtitles
                                                             : PlayerPanel::TabAudio;
                open_panel(ui, tab);
            }
            return true;
        default: break;
    }
    if (!controls_ && in_menu_ && playback_) {
        // A disc menu: its buttons.
        using K = Playback::MenuKey;
        const K k = e.action == Action::Up     ? K::Up
                    : e.action == Action::Down ? K::Down
                    : e.action == Action::Left ? K::Left
                    : e.action == Action::Right ? K::Right
                                                : K::Activate;
        const bool menu_key = e.action == Action::Up || e.action == Action::Down || e.action == Action::Left ||
                              e.action == Action::Right || e.action == Action::Confirm;
        if (menu_key) {
            if (e.action == Action::Confirm ? is_press(e) : is_press_or_repeat(e)) playback_->navigate(k);
            return true;
        }
    }
    if (!controls_) {
        // Controls hidden: the catcher has focus and every key lands here.
        switch (e.action) {
            case Action::Left:
            case Action::Right:
                if (is_press_or_repeat(e)) skip(ui, e.action == Action::Left ? -kSkipMs : kSkipMs);
                return true;
            case Action::Confirm:
                if (is_press(e)) toggle_pause(ui);
                return true;
            default:
                if (is_press(e)) show_controls(ui, true);
                return true;
        }
    }
    // Up from the top of the controls (the seek bar: nothing is above it) hides them, as in other TV
    // players. Up from the buttons still moves to the seek bar (the focus moves after this runs).
    if (e.action == Action::Up && !panel_->visible() && ui.is_focused(seek_)) {
        if (is_press(e)) hide_controls(ui, "Up");
        return true;
    }
    idle_s_ = 0;
    return Screen::on_action(ui, e);
}

void PlayerScreen::update(Ui &ui, float dt) {
    Screen::update(ui, dt);
    if (pip_buttons_s_ > 0 && (pip_buttons_s_ -= dt) <= 0) show_pip_buttons(false);
    if (!playback_ || closing_) return;
    playback_->tick();
    // The video plays on under a dialog (a list of colours, a menu); only the bar's work below waits.
    const bool dialog = ui.dialog_count() > 0;
    video_->poll();
    if (playback_->video_plane()) update_subtitles(dt);
    if (!second_.empty()) place_second_subtitle();
    if (effects_wait_s_ > 0 && (effects_wait_s_ -= dt) <= 0) {
        effects_wait_s_ = 0;
        reopen_for_effects(ui);
        if (!playback_) return;
    }
    if (encoding_wait_s_ > 0 && (encoding_wait_s_ -= dt) <= 0) {
        encoding_wait_s_ = 0;
        effects_wait_s_ = 0;  // the reopened file takes the effects as they are
        reopen(ui, tr("Reading the subtitles again…"));
        if (!playback_) return;
    }

    const PlayState state = playback_->state();
    // A sign-in the viewer just cancelled: the software path would only ask again.
    const bool declined = std::chrono::steady_clock::now() - s_.login_cancelled < std::chrono::seconds(10);
    if (state == PlayState::Error && declined) {
        WNK_LOGI(kCat, "sign-in cancelled: not trying again");
        ui.toast(tr("Not signed in: this share needs a user name and password."));
        leave_notice_ = tr("Pylon: not signed in. This share needs a user name and password.");
        s_.login_cancelled = {};
        close(ui);
        return;
    }
    if (state == PlayState::Error && playback_->can_fall_back() && !software_) {
        WNK_LOGW(kCat, "TV decoder refused it (%s): software path", playback_->error().c_str());
        ui.toast(tr("The TV decoder cannot play this file. Playing it in software."));
        stop_current();
        software_ = true;
        start(ui);
        return;
    }
    if (state == PlayState::Error) {
        const std::string err = playback_->error();
        WNK_LOGW(kCat, "playback failed: %s", err.c_str());
        ui.toast(err.empty() ? tr("Cannot play this file.") : tr("Cannot play this file: {error}", {{"error", err}}));
        leave_notice_ = err.empty() ? tr("Pylon cannot play this file.")
                                    : tr("Pylon cannot play this file: {error}", {{"error", err}});
        if (has_next() && settings_.autoplay) {
            go_to(ui, +1);
        } else {
            close(ui);
        }
        return;
    }
    if (state == PlayState::Ended) {
        WNK_LOGI(kCat, "playback ended");
        ended_ = true;
        ended(ui);
        return;
    }
    if (!applied_ && (state == PlayState::Playing || state == PlayState::Paused)) apply_session();
    // Disc menus: checked a few times a second; entering one hides the controls so the remote's
    // arrows reach its buttons.
    if (!background_ && (menu_check_s_ += dt) >= 0.25f) {
        menu_check_s_ = 0;
        bool menu = playback_->in_menu();
        if (menu && !in_menu_ && !menu_skipped_ && s_.settings != nullptr && !s_.settings->disc_menus) {
            // Disc menus off: most discs go to their menu from their first program anyway; the main
            // film (the longest title) instead, once. The panel's Titles list still has the menu.
            menu_skipped_ = true;
            const auto titles = playback_->titles();
            int main = -1;
            for (size_t k = 0; k < titles.size(); ++k)
                if (!titles[k].menu && (main < 0 || titles[k].length_ms > titles[static_cast<size_t>(main)].length_ms))
                    main = static_cast<int>(k);
            if (main >= 0) {
                WNK_LOGI(kCat, "disc menus off: the main film (%s)", titles[static_cast<size_t>(main)].name.c_str());
                playback_->set_title(main);
                menu = false;
            }
        }
        if (menu && !in_menu_) {
            WNK_LOGI(kCat, "disc menu");
            hide_controls(ui, "disc menu");
            ui.toast(tr("Disc menu: arrows and OK choose. Back shows the controls."), 4000);
        } else if (!menu && in_menu_) {
            WNK_LOGI(kCat, "disc menu left");
        }
        in_menu_ = menu;
    }
    // Something on screen: a frame drawn by the app, or (video plane) the TV playing.
    const bool shown = playback_->video_plane() ? state == PlayState::Playing || state == PlayState::Paused
                                                : video_->has_frame();
    // A start point past the end (a caller's position in other units than ours): from the start.
    if (start_at_ms_ >= 0 && shown && playback_->length_ms() > 0 && start_at_ms_ >= playback_->length_ms()) {
        WNK_LOGI(kCat, "start point past the end (%lld ms of %lld): ignored", static_cast<long long>(start_at_ms_),
                 static_cast<long long>(playback_->length_ms()));
        resume_note_ = false;
        start_at_ms_ = -1;
    }
    if (start_at_ms_ >= 0 && shown && playback_->seekable()) {
        WNK_LOGI(kCat, "starting at %lld ms", static_cast<long long>(start_at_ms_));
        playback_->seek_ms(start_at_ms_);
        if (resume_note_ && !pip_)  // not over the app below
            ui.toast(tr("Continuing from {time}", {{"time", clock_text(start_at_ms_)}}),
                     5000);
        resume_note_ = false;
        start_at_ms_ = -1;
    }
    if (pending_panel_ >= 0 && applied_ && shown && !background_ && !pip_) {  // in the box: once on the whole screen
        open_panel(ui, pending_panel_);
        pending_panel_ = -1;
    }

    const int64_t t = playback_->time_ms(), len = playback_->length_ms();
    // A-B repeat.
    if (settings_.a_ms >= 0 && settings_.b_ms > settings_.a_ms && t >= settings_.b_ms) playback_->seek_ms(settings_.a_ms);
    // Sleep timer (minutes); "end of file" is handled in ended().
    if (settings_.sleep_left_s > 0 && state == PlayState::Playing) {
        settings_.sleep_left_s -= dt;
        if (settings_.sleep_left_s <= 0) {
            ui.toast(tr("Sleep timer: playback stopped."));
            close(ui);
            return;
        }
    }
    // The rest is the screen's: the bar's time, chapter and marks, the auto-hide. Kept in the background,
    // and under a dialog too, where none of it shows (the time label alone relaid the whole screen,
    // dialog and all, every second); the history is still written.
    if (background_ || dialog) {
        if (shown) spinner_->set_visible(false);  // a first frame that came under the dialog
        if ((history_s_ += dt) >= 10 && state == PlayState::Playing) {
            history_s_ = 0;
            remember_position();
        }
        return;
    }

    // What the focused round button does (icons alone leave people guessing).
    std::string hint;
    if (controls_ && ui.has_focus_within(buttons_))
        if (const View *f = ui.focused()) hint = f->accessible_text();
    button_hint_->set_text(hint);
    time_->set_text(clock_text(t));
    length_->set_text(len > 0 ? clock_text(len) : "");
    seek_->progress = len > 0 ? static_cast<float>(t) / static_cast<float>(len) : 0;
    seek_->length_ms = len;
    seek_->a = settings_.a_ms >= 0 && len > 0 ? static_cast<float>(settings_.a_ms) / len : -1;
    seek_->b = settings_.b_ms >= 0 && len > 0 ? static_cast<float>(settings_.b_ms) / len : -1;
    play_->set_paused(state == PlayState::Paused);
    const std::string d = playback_->describe();
    if (!d.empty() && format_->text() != d) {
        format_->set_text(d);
        format_->set_visible(true);
    }

    // Twice a second: chapter name, chapter marks, "Ends at", the speed actually playing (an engine
    // may refuse one: the TV decoder above 60 fps of video).
    clock_s_ += dt;
    speed_settle_s_ -= dt;
    history_s_ += dt;
    if (history_s_ >= 10 && state == PlayState::Playing) {
        history_s_ = 0;
        remember_position();
    }
    if (clock_s_ >= 0.5f) {
        clock_s_ = 0;
        if (playback_->can_change_rate() && applied_ && speed_settle_s_ <= 0) {
            const float r = playback_->rate();
            size_t best = 0;
            for (size_t i = 1; i < std::size(kSpeeds); ++i)
                if (std::abs(kSpeeds[i] - r) < std::abs(kSpeeds[best] - r)) best = i;
            if (static_cast<int>(best) != settings_.speed) {
                ui.toast(tr("{speed} is too fast for this video here; playing at {actual}.",
                            {{"speed", kSpeedNames[static_cast<size_t>(settings_.speed)]}, {"actual", kSpeedNames[best]}}));
                settings_.speed = static_cast<int>(best);
            }
            speed_btn_->set_text(kSpeedNames[best]);
        }
        // A disc menu's "chapters" are VLC's ways into the disc's menus (Resume, Root, ...): not shown.
        const auto chapters = in_menu_ ? std::vector<Chapter>{} : playback_->chapters();
        const int c = playback_->chapter();
        chapter_->set_text(in_menu_ ? tr("Disc menu")
                           : c >= 0 && c < static_cast<int>(chapters.size())
                               ? tr("Chapter {number} · {name}", {{"number", std::to_string(c + 1)},
                                                                  {"name", chapters[static_cast<size_t>(c)].name}})
                               : std::string());
        seek_->marks.clear();
        if (len > 0)
            for (const auto &ch : chapters) seek_->marks.push_back(static_cast<float>(ch.start_ms) / len);
        if (len > 0) {
            const float rate = playback_->can_change_rate() ? std::max(0.1f, kSpeeds[settings_.speed]) : 1.0f;  // settled above
            const std::time_t end = std::time(nullptr) + static_cast<std::time_t>((len - t) / 1000 / rate);
            char buf[32];
            std::strftime(buf, sizeof buf, "%H:%M", std::localtime(&end));
            std::string s = tr("Ends at {time}", {{"time", buf}});
            if (settings_.sleep_left_s > 0)
                s = tr("{ends} · sleep in {time}",
                       {{"ends", s}, {"time", clock_text(static_cast<int64_t>(settings_.sleep_left_s * 1000))}});
            ends_->set_text(s);
        }
    }

    const bool waiting = state == PlayState::Opening || (!shown && d.empty());
    spinner_->set_visible(waiting && !pip_);  // not in the middle of the app below
    if (!reported_ && shown) {
        reported_ = true;
        WNK_LOGI(kCat, "first frame shown (%s)", d.c_str());
    }

    // The Magic Remote's pointer: moving it brings the hidden controls (not over a disc menu, which takes
    // the arrows) and keeps them while it moves. A few units are the hand's drift, not a move.
    const wnk::Point at = ui.pointer_position();
    if (ui.pointer_active() && std::hypot(at.x - pointer_at_.x, at.y - pointer_at_.y) > 8) {
        pointer_at_ = at;
        idle_s_ = 0;
        if (!controls_ && !panel_->visible() && !in_menu_) {
            show_controls(ui, false);
            WNK_LOGI(kCat, "player controls shown by the pointer");
        }
    }

    // Auto-hide while playing video; audio-only, paused and an open panel keep the controls.
    if (controls_ && !panel_->visible() && state == PlayState::Playing && shown) {
        idle_s_ += dt;
        if (idle_s_ >= static_cast<float>(bar_hide_s_)) hide_controls(ui, "idle");
    }
    const float speed = dt * 5;  // ~200 ms fades
    overlay_alpha_ += std::clamp(overlay_target_ - overlay_alpha_, -speed, speed);
    overlay_->set_opacity(overlay_alpha_);
}

}  // namespace vplayer
