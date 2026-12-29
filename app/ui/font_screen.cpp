// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/font_screen.hpp"

#include "tr.hpp"
#include "ui/theme.hpp"

#include "wnk/render/renderer.hpp"

#include <map>
#include <utility>

namespace vplayer::ui {

using namespace wnk::ui;
using wnk::Rect;
namespace input = wnk::input;
namespace render = wnk::render;

namespace {
constexpr float kRowH = 108, kRadius = 22, kPadX = 32, kNameSize = 36, kLineSize = 22;

// The fonts the rows draw their names in, loaded once (the kit keeps a font for the app's life).
render::FontId font_for(render::Renderer &r, const std::string &path, render::FontId fallback) {
    static std::map<std::string, render::FontId> loaded;
    auto it = loaded.find(path);
    if (it == loaded.end()) it = loaded.emplace(path, r.load_font_file(path)).first;
    return it->second != render::kNoFont ? it->second : fallback;
}

std::string weights(const FontFamily &f) {
    std::string s = weight_name(f.regular_weight);
    if (f.bold != f.regular) s += std::string(" · ") + weight_name(f.bold_weight);
    return s;
}
}  // namespace

// A family: its name in its own font, its weights under it, "In use" on the right for the one chosen.
// Focus is the whole row in the focus's fill, as the lists' rows.
class FontScreen::Row : public View {
 public:
    Row(FontFamily family, bool in_use, std::function<void(Ui &)> on_pick)
        : family_(std::move(family)), in_use_(in_use), on_pick_(std::move(on_pick)) {
        set_focusable(true);
        set_focus_ring(false);
        set_width(Dim::fill());
        set_height(Dim::fixed(kRowH));
        set_background(col::surface, kRadius);
        name = family_.pylon_default ? std::string("fonts.default") : "fonts." + family_.name;
    }
    const FontFamily &family() const { return family_; }
    void set_in_use(bool on) { in_use_ = on; }
    std::string accessible_text() const override {
        return family_.name + ", " + weights(family_) + (in_use_ ? ", " + tr("In use") : std::string());
    }
    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (e.phase == input::Phase::Press) on_pick_(ui);
        return true;
    }

 protected:
    void on_focus_changed(Ui &, bool focused) override {
        focused_ = focused;
        set_background(focused ? col::focus : col::surface, kRadius);
    }
    void draw(Ui &ui) override {
        View::draw(ui);
        render::Renderer &r = ui.renderer();
        const Rect f = frame();
        render::TextStyle mark;
        mark.font = ui.theme().bold;
        mark.size = kLineSize;
        mark.color = ui.fade(focused_ ? col::on_focus : col::accent);
        const std::string use = in_use_ ? tr("In use") : std::string();
        const float use_w = use.empty() ? 0 : r.measure_text(mark, use);
        if (!use.empty()) r.draw_text(mark, {f.x + f.w - kPadX - use_w, f.y + (f.h - r.line_height(mark)) / 2 + r.ascent(mark)}, use);

        render::TextStyle title;
        title.font = font_for(r, family_.regular, ui.theme().regular);
        title.size = kNameSize;
        title.color = ui.fade(focused_ ? col::on_focus : col::text);
        render::TextStyle line;
        line.font = ui.theme().regular;
        line.size = kLineSize;
        line.color = ui.fade(focused_ ? col::on_focus_soft : col::muted);
        const float gap = 6, h = r.line_height(title) + gap + r.line_height(line);
        const float top = f.y + (f.h - h) / 2;
        r.push_clip({f.x, f.y, f.w - kPadX - use_w - (use.empty() ? 0 : 24), f.h});
        r.draw_text(title, {f.x + kPadX, top + r.ascent(title)}, family_.name);
        r.draw_text(line, {f.x + kPadX, top + r.line_height(title) + gap + r.ascent(line)}, weights(family_));
        r.pop_clip();
    }
    void draw_over(Ui &ui) override {
        View::draw_over(ui);
        if (!focused_) draw_glass_edge(ui, frame(), kRadius);
    }

 private:
    FontFamily family_;
    bool in_use_ = false, focused_ = false;
    std::function<void(Ui &)> on_pick_;
};

FontScreen::FontScreen(std::string current, const std::string &fonts_dir, Pick on_pick)
    : Screen("fonts"), current_(std::move(current)), on_pick_(std::move(on_pick)) {
    set_background(col::background);
    add<Backdrop>();
    auto &root = add<Column>(24);
    root.set_width(Dim::fill());
    root.set_height(Dim::fill());
    root.set_padding(Insets{metric::screen_x, metric::screen_y, metric::screen_x, metric::screen_y});

    auto &title = root.add<Label>(tr("Font"));
    title.set_font_size(60);
    title.set_bold(true);
    auto &note = root.add<Label>(tr("The interface's text. The new font shows the next time Pylon starts."));
    note.set_font_size(26);
    note.set_color(col::muted);

    auto &scroll = root.add<ScrollView>();
    scroll.set_width(Dim::fill());
    scroll.set_height(Dim::fill());
    scroll.margin = 120;
    list_ = &scroll.add<Column>(14);
    list_->set_width(Dim::fill());
    list_->set_padding(Insets{8, 8, 8, 8});
    spinner_ = &list_->add<Spinner>(64);
    spinner_->set_align(Align::Center, Align::Start);

    auto &hint = root.add<Label>(tr("Fonts put in {folder} show here too (.ttf, .otf).", {{"folder", fonts_dir}}));
    hint.set_font_size(22);
    hint.set_color(col::muted);
    hint.set_max_lines(2);
}

void FontScreen::set_families(Ui &ui, std::vector<FontFamily> families) {
    list_->clear_children();
    spinner_ = nullptr;
    rows_.clear();
    Row *in_use = nullptr;
    auto heading = [this](const std::string &text) {
        auto &h = list_->add<Label>(text);
        h.set_font_size(26);
        h.set_bold(true);
        h.set_color(col::muted);
        h.set_padding(Insets{8, 18, 0, 4});
    };
    for (int system = 0; system < 2; ++system) {
        bool first = true;
        for (const auto &f : families) {
            if (f.system != (system == 1)) continue;
            if (first) heading(system == 1 ? tr("On the TV") : tr("In Pylon"));
            first = false;
            const bool use = f.regular == current_;
            auto &row = list_->add<Row>(f, use, [this, f](Ui &u) { pick(u, f); });
            rows_.push_back(&row);
            if (use) in_use = &row;
        }
    }
    if (!rows_.empty()) ui.focus(in_use != nullptr ? in_use : rows_.front());
}

void FontScreen::pick(Ui &ui, const FontFamily &f) {
    current_ = f.regular;
    for (auto *r : rows_) r->set_in_use(r->family().regular == current_);
    if (on_pick_) on_pick_(ui, f);
}

}  // namespace vplayer::ui
