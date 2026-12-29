// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/settings_screen.hpp"

#include "tr.hpp"
#include "ui/theme.hpp"

#include "wnk/log.hpp"
#include "wnk/render/renderer.hpp"

#include <algorithm>
#include <utility>

namespace vplayer::ui {

using namespace wnk::ui;
namespace input = wnk::input;
namespace render = wnk::render;

namespace {
constexpr float kNavW = 480, kItemH = 88, kRadius = 22;
}  // namespace

// An entry on the left: the current section has a dark fill and an accent bar; focus is solid white.
class SettingsScreen::SectionButton : public View {
 public:
    SectionButton(std::string text, std::function<void(Ui &)> on_pick, std::function<void(Ui &)> on_focus)
        : text_(std::move(text)), on_pick_(std::move(on_pick)), on_focus_(std::move(on_focus)) {
        set_height(Dim::fixed(kItemH));
        set_width(Dim::fill());
        set_focusable(true);
        set_focus_ring(false);
        accessible_label = text_;
    }
    bool current = false;
    bool link = false;  // About: OK opens it; Right stays put (it opened the dialog too)

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (link && e.action == input::Action::Right) return true;
        if (e.action != input::Action::Confirm && e.action != input::Action::Right) return false;
        if (e.phase == input::Phase::Press) on_pick_(ui);
        return true;
    }

 protected:
    void on_focus_changed(Ui &ui, bool focused) override {
        focused_ = focused;
        if (focused && on_focus_) on_focus_(ui);
    }
    void draw(Ui &ui) override {
        render::Renderer &r = ui.renderer();
        const wnk::Rect f = frame();
        render::TextStyle st;
        st.font = ui.theme().bold;
        st.size = 30;
        if (focused_) {
            r.fill_rect(f, ui.fade(col::focus), kRadius);
            st.color = col::on_focus;
        } else if (current) {
            r.fill_rect(f, ui.fade(col::raised_focused), kRadius);
            r.fill_rect({f.x, f.y + 16, 6, f.h - 32}, ui.fade(col::accent), 3);
            st.color = col::text;
        } else {
            r.fill_rect(f, ui.fade(col::surface), kRadius);
            st.color = col::text_soft;
        }
        st.color = ui.fade(st.color);
        r.draw_text(st, {f.x + 32, f.y + (f.h - r.line_height(st)) / 2 + r.ascent(st)}, text_);
    }

 private:
    std::string text_;
    std::function<void(Ui &)> on_pick_, on_focus_;
    bool focused_ = false;
};

// The rows' column: tells the screen which section the focus is in.
class SettingsScreen::Body : public Column {
 public:
    explicit Body(SettingsScreen &screen) : Column(14), screen_(screen) {}

 protected:
    void on_descendant_focused(Ui &ui, View *child, View *focused) override {
        Column::on_descendant_focused(ui, child, focused);
        const int s = screen_.section_of(child);
        if (s >= 0) screen_.set_current(s);
    }

 private:
    SettingsScreen &screen_;
};

SettingsScreen::SettingsScreen() : Screen("settings") {
    set_background(col::background);
    add<Backdrop>();  // the accents, with a solid background nothing
    auto &root = add<Column>(40);
    root.set_width(Dim::fill());
    root.set_height(Dim::fill());
    root.set_padding(Insets{metric::screen_x, metric::screen_y, metric::screen_x, 64});

    auto &header = root.add<Row>(28);
    header.set_height(Dim::fixed(80));
    auto &title = header.add<Label>(tr("Settings"));
    title.set_font_size(60);
    title.set_bold(true);
    title.set_align(Align::Start, Align::Center);

    auto &content = root.add<Row>(56);
    content.set_width(Dim::fill());
    content.set_height(Dim::fill());

    nav_ = &content.add<Column>(12);
    nav_->set_width(Dim::fixed(kNavW));
    nav_->set_height(Dim::fill());
    nav_->set_focus_scope(false, true);
    nav_->name = "settings.sections";
    list_ = &nav_->add<Column>(12);
    list_->set_width(Dim::fill());
    nav_->add<View>().set_height(Dim::fill());  // the links sit at the bottom

    auto &panel = content.add<GlassPanel>();
    panel.set_width(Dim::fill());
    panel.set_height(Dim::fill());
    panel.set_background(col::surface, 32);
    panel.set_padding(Insets{48, 40, 48, 40});
    scroll_ = &panel.add<ScrollView>();
    scroll_->set_width(Dim::fill());
    scroll_->set_height(Dim::fill());
    scroll_->margin = 120;
    body_ = &scroll_->add<Body>(*this);
    body_->set_width(Dim::fill());
    body_->set_padding(Insets{8, 8, 8, 8});
}

Column &SettingsScreen::body() { return *body_; }

void SettingsScreen::section(const std::string &title) {
    const int index = static_cast<int>(sections_.size());
    auto &h = body_->add<Label>(title);
    h.set_font_size(40);
    h.set_bold(true);
    h.set_padding(Insets{0, index == 0 ? 0.0f : 28.0f, 0, 6});
    auto &b = list_->add<SectionButton>(
        title, [this, index](Ui &ui) { enter(ui, index); },
        [this, index](Ui &) {
            set_current(index);
            scroll_to_section(index);
        });
    b.name = "settings.section." + std::to_string(index);
    sections_.push_back({&b, &h});
    if (current_ < 0) set_current(0);
}

void SettingsScreen::add_link(const std::string &title, std::function<void(Ui &)> on_pick) {
    auto &b = nav_->add<SectionButton>(title, std::move(on_pick), nullptr);
    b.link = true;
    b.name = "settings.link." + std::to_string(links_++);
}

void SettingsScreen::set_clock(const UiClock &look) {
    if (clock_ == nullptr) clock_ = &add<ScreenClock>();  // over the rows, as on the main screen
    const bool was = clock_->visible();
    clock_->set_look(look);
    if (clock_->visible() != was) WNK_LOGI("ui", "settings clock %s", clock_->visible() ? "shown" : "hidden");
}

void SettingsScreen::set_current(int index) {
    if (index == current_) return;
    current_ = index;
    for (size_t i = 0; i < sections_.size(); ++i) sections_[i].button->current = static_cast<int>(i) == index;
}

int SettingsScreen::section_of(const View *row) const {
    const auto &kids = body_->children();
    int s = -1;
    size_t k = 0;
    for (size_t i = 0; i < kids.size(); ++i) {
        if (k < sections_.size() && kids[i].get() == sections_[k].heading) s = static_cast<int>(k++);
        if (kids[i].get() == row) return s;
    }
    return -1;
}

void SettingsScreen::enter(Ui &ui, int index) {
    if (index < 0 || index >= static_cast<int>(sections_.size())) return;
    const auto &kids = body_->children();
    bool after = false;
    for (const auto &k : kids) {
        if (k.get() == sections_[static_cast<size_t>(index)].heading) {
            after = true;
            continue;
        }
        if (after && k->visible() && k->focusable() && k->enabled()) {
            ui.focus(k.get());
            return;
        }
        if (after && k->visible() && ui.focus_within(k.get())) return;
    }
}

void SettingsScreen::scroll_to_section(int index) {
    if (index < 0 || index >= static_cast<int>(sections_.size())) return;
    const View *h = sections_[static_cast<size_t>(index)].heading;
    scroll_->scroll_to(std::clamp(h->frame().y - body_->frame().y, 0.0f, scroll_->max_scroll()));
}

void SettingsScreen::on_show(Ui &ui) {
    Screen::on_show(ui);
    if (!first_show_) return;
    first_show_ = false;
    if (!sections_.empty()) ui.focus(sections_.front().button);
}

bool SettingsScreen::on_back(Ui &ui) {
    // From the rows: back to the sections first.
    if (ui.has_focus_within(body_) && current_ >= 0) {
        ui.focus(sections_[static_cast<size_t>(current_)].button);
        return true;
    }
    return false;
}

}  // namespace vplayer::ui
