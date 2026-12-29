// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/nav_rail.hpp"

#include "ui/theme.hpp"

#include "wnk/render/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace vplayer::ui {

using namespace wnk::ui;
namespace input = wnk::input;
namespace render = wnk::render;

namespace {
constexpr float kItemH = 84, kRadius = 22, kBar = 6, kIcon = 38, kLabel = 30;

// The app's mark: its rounded square (logo-pylon.svg: rx 26 of 120) and the glow around it.
constexpr float kMark = 64, kMarkCorner = kMark * 26 / 120, kGlow = 22, kGlowAlpha = 0.75f;
constexpr float kHalo = 28;  // how much farther a click's halo spreads
// The middle of the mark's gradient (#FFA62B to #FF7A00). Not the theme's accent: the mark keeps
// its own orange in every theme.
constexpr Color kMarkOrange = Color::hex(0xFF8A00FF);

// A white square, `px` pixels a side, with the mark's rounded square opaque in the middle and the alpha
// falling off outside it to nothing at kGlow.
std::vector<uint8_t> glow_mask(int px) {
    std::vector<uint8_t> rgba(static_cast<size_t>(px) * px * 4);
    const float side = kMark + 2 * kGlow, per_px = side / px, half = kMark / 2;
    for (int y = 0; y < px; ++y) {
        for (int x = 0; x < px; ++x) {
            // The distance outside the rounded square, in logical units (negative inside).
            const float qx = std::fabs((x + 0.5f) * per_px - side / 2) - half + kMarkCorner;
            const float qy = std::fabs((y + 0.5f) * per_px - side / 2) - half + kMarkCorner;
            const float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) -
                            kMarkCorner;
            const float t = std::clamp(1 - d / kGlow, 0.0f, 1.0f);
            uint8_t *p = &rgba[(static_cast<size_t>(y) * px + x) * 4];
            p[0] = p[1] = p[2] = 255;
            p[3] = static_cast<uint8_t>(std::lround(t * t * 255));
        }
    }
    return rgba;
}
}  // namespace

// The mark at the top of the rail. It glows in its orange while the pointer is over it, fading in and
// out, and a click (NavRail::logo_pointer) flashes the glow and sends a halo out from it. It never takes
// focus: the pointer's hover focuses only focusable views.
class NavRail::Logo : public View {
 public:
    Logo() {
        set_size(kMark, kMark);
        set_align(Align::Start, Align::Center);
        auto &img = add<ImageView>(icon("logo-pylon"));
        img.set_size(kMark, kMark);
        img.set_fit(ImageFit::Contain);
        glow_.rate = 14;  // about a third of a second each way
    }
    ~Logo() override {
        if (renderer_ != nullptr && glow_tex_ != render::kNoTexture) renderer_->destroy_texture(glow_tex_);
    }

    void flash() { flash_ = 1; }

    void update(Ui &ui, float dt) override {
        View::update(ui, dt);
        const bool over =
            ui.pointer_active() && ui.top_dialog() == nullptr && screen_rect().contains(ui.pointer_position());
        glow_.target = over ? 100 : 0;  // percent: Smoothed settles within 0.05 of it
        glow_.step(dt);
        flash_ *= std::exp(-6 * dt);  // about half a second
        if (flash_ < 0.01f) flash_ = 0;
    }

 protected:
    void draw(Ui &ui) override {
        View::draw(ui);
        if (glow_.value <= 0 && flash_ <= 0) return;
        render::Renderer &r = ui.renderer();
        if (glow_tex_ == render::kNoTexture) {
            const float scale = std::clamp(r.mapping().scale, 1.0f, 2.0f);
            const int px = static_cast<int>(std::ceil((kMark + 2 * kGlow) * scale));
            const std::vector<uint8_t> mask = glow_mask(px);
            glow_tex_ = r.create_texture(px, px, mask.data());
            if (glow_tex_ == render::kNoTexture) return;
            renderer_ = &r;
        }
        const wnk::Rect f = frame();
        const auto grown = [&f](float by) { return wnk::Rect{f.x - by, f.y - by, f.w + 2 * by, f.h + 2 * by}; };
        // A click's halo: the glow spreading out and fading, under the glow itself.
        if (flash_ > 0)
            r.draw_image(glow_tex_, grown(kGlow + kHalo * (1 - flash_)), ui.fade(kMarkOrange.with_alpha(0.6f * flash_)));
        // The glow, at full strength while a click flashes.
        const float a = kGlowAlpha * glow_.value / 100;
        r.draw_image(glow_tex_, grown(kGlow), ui.fade(kMarkOrange.with_alpha(a + (1 - a) * flash_)));
    }

 private:
    Smoothed glow_;
    float flash_ = 0;  // a click's flash: 1 on the click, decaying to 0
    render::TextureId glow_tex_ = render::kNoTexture;
    render::Renderer *renderer_ = nullptr;  // the texture's owner
};

class NavRail::NavItem : public Row {
 public:
    NavItem(const Item &item, std::function<void(Ui &)> on_pick)
        : Row(24), icon_(item.icon), on_pick_(std::move(on_pick)) {
        set_height(Dim::fixed(kItemH));
        set_padding(Insets{24, 0, 24, 0});
        set_focusable(true);
        set_focus_ring(false);  // the white fill is the focus
        accessible_label = item.label;
        name = item.name;
        img_ = &add<ImageView>("");
        img_->set_fit(ImageFit::Contain);
        img_->set_size(kIcon, kIcon);
        img_->set_align(Align::Start, Align::Center);
        label_ = &add<Label>(item.label);
        label_->set_font_size(kLabel);
        label_->set_bold(true);
        label_->set_align(Align::Start, Align::Center);
        restyle();
    }

    void set_current(bool on) {
        current_ = on;
        restyle();
    }

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (e.phase == input::Phase::Press) on_pick_(ui);
        return true;
    }

 protected:
    void on_focus_changed(Ui &, bool focused) override {
        focused_ = focused;
        restyle();
    }
    void draw(Ui &ui) override {
        Row::draw(ui);
        if (!current_ || focused_) return;
        const wnk::Rect f = frame();
        ui.renderer().fill_rect({f.x, f.y + 14, kBar, f.h - 28}, ui.fade(col::accent), kBar / 2);
    }

 private:
    void restyle() {
        const char *shade = focused_ ? on_focus_icons() : current_ ? "-accent" : "";
        img_->set_url(icon(("nav-" + icon_ + shade).c_str()));
        label_->set_color(focused_ ? col::on_focus : current_ ? col::text : col::text_soft);
        if (focused_) {
            set_background(col::focus, kRadius);
        } else if (current_) {
            set_background(col::raised_focused, kRadius);
        } else {
            set_background(Color::hex(0x00000000), kRadius);
        }
    }

    std::string icon_;
    std::function<void(Ui &)> on_pick_;
    ImageView *img_ = nullptr;
    Label *label_ = nullptr;
    bool current_ = false, focused_ = false;
};

// The music playing in the background: a note, the title and a line under it; white when focused.
class NavRail::NowPlaying : public Row {
 public:
    explicit NowPlaying(std::function<void(Ui &)> on_pick) : Row(20), on_pick_(std::move(on_pick)) {
        set_padding(Insets{24, 16, 20, 16});
        set_focusable(true);
        set_focus_ring(false);
        name = "nav.now_playing";
        img_ = &add<ImageView>("");
        img_->set_fit(ImageFit::Contain);
        img_->set_size(kIcon, kIcon);
        img_->set_align(Align::Start, Align::Center);
        auto &text = add<Column>(2);
        text.set_width(Dim::fill());
        text.set_align(Align::Start, Align::Center);
        title_ = &text.add<Label>("");
        title_->set_font_size(26);
        title_->set_bold(true);
        title_->set_max_lines(1);
        detail_ = &text.add<Label>("");
        detail_->set_font_size(20);
        detail_->set_max_lines(1);
        restyle();
    }

    void set(const std::string &title, const std::string &detail, bool paused) {
        if (title_->text() != title) title_->set_text(title);
        if (detail_->text() != detail) detail_->set_text(detail);
        paused_ = paused;
        accessible_label = title + ", " + detail;
        restyle();
    }

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (e.phase == input::Phase::Press && on_pick_) on_pick_(ui);
        return true;
    }

 protected:
    void on_focus_changed(Ui &, bool focused) override {
        focused_ = focused;
        restyle();
    }

 private:
    void restyle() {
        img_->set_url(icon(focused_ ? (std::string("nav-music") + on_focus_icons()).c_str() : paused_ ? "nav-music" : "nav-music-accent"));
        title_->set_color(focused_ ? col::on_focus : col::text);
        detail_->set_color(focused_ ? col::on_focus : col::text_soft);
        set_background(focused_ ? col::focus : col::raised_focused, kRadius);
    }

    std::function<void(Ui &)> on_pick_;
    ImageView *img_ = nullptr;
    Label *title_ = nullptr, *detail_ = nullptr;
    bool focused_ = false, paused_ = false;
};

NavRail::NavRail(std::vector<Item> items, Item bottom, Handler on_pick, std::function<void(Ui &)> on_right)
    : Column(10), on_right_(std::move(on_right)) {
    set_width(Dim::fixed(metric::rail_w));
    set_height(Dim::fill());
    set_background(col::rail);  // clear over the accents (Solid background off)
    set_padding(Insets{48, 56, 28, 56});
    // Coming back into the rail lands on the item focused last (the current section, after a pick).
    set_focus_scope(false, true);

    auto &brand = add<Row>(18);
    brand.set_padding(Insets{12, 0, 0, 36});
    logo_ = &brand.add<Logo>();
    auto &word = brand.add<Label>("Pylon");
    word.set_font_size(40);
    word.set_bold(true);
    word.set_align(Align::Start, Align::Center);
    brand.set_height(Dim::fixed(72 + 36));

    auto pick = [this, on_pick](int index) { return [on_pick, index](Ui &ui) { on_pick(ui, index); }; };
    for (size_t i = 0; i < items.size(); ++i) items_.push_back(&add<NavItem>(items[i], pick(static_cast<int>(i))));
    add<View>().set_height(Dim::fill());
    now_ = &add<NowPlaying>([this](Ui &ui) {
        if (on_open_now_playing) on_open_now_playing(ui);
    });
    now_->set_visible(false);
    items_.push_back(&add<NavItem>(bottom, pick(static_cast<int>(items.size()))));
}

void NavRail::set_now_playing(const std::string &title, const std::string &detail, bool paused) {
    now_->set_visible(!title.empty());
    if (!title.empty()) now_->set(title, detail, paused);
}

View *NavRail::now_playing() const { return now_; }

void NavRail::logo_pointer(Ui &ui, bool press, wnk::Point logical) {
    const bool over = logo_->screen_rect().contains(logical);
    if (press) {
        logo_pressed_ = over;
        return;
    }
    const bool click = logo_pressed_ && over;
    logo_pressed_ = false;
    if (!click) return;
    logo_->flash();
    if (on_logo_click) on_logo_click(ui);
}

std::vector<View *> NavRail::order() const {
    std::vector<View *> out(items_.begin(), items_.end() - 1);
    if (now_->visible()) out.push_back(now_);
    out.push_back(items_.back());
    return out;
}

void NavRail::set_current(int index) {
    current_ = index;
    for (size_t i = 0; i < items_.size(); ++i) items_[i]->set_current(static_cast<int>(i) == index);
}

View &NavRail::item(int index) { return *items_.at(static_cast<size_t>(index)); }

bool NavRail::on_action(Ui &ui, const input::ActionEvent &e) {
    using input::Action;
    const std::vector<View *> all = order();
    const auto it = std::find(all.begin(), all.end(), ui.focused());
    if (it == all.end()) return Column::on_action(ui, e);
    const auto at = static_cast<size_t>(it - all.begin());
    if (e.action == Action::Right) {
        if (e.phase == input::Phase::Press && on_right_) on_right_(ui);
        return true;
    }
    if (e.action == Action::Left) return true;  // the screen's edge
    if (e.action != Action::Up && e.action != Action::Down) return Column::on_action(ui, e);
    // Along the list (the spacer before Settings is skipped); the ends stay put.
    const bool up = e.action == Action::Up;
    if ((up && at == 0) || (!up && at + 1 == all.size())) return true;
    if (e.phase == input::Phase::Release) return true;
    ui.focus(all[up ? at - 1 : at + 1]);
    return true;
}

}  // namespace vplayer::ui
