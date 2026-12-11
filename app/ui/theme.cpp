// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/theme.hpp"

#include "kit_compat/image_fade.hpp"
#include "tr.hpp"

#include "wnk/log.hpp"

#include "wnk/render/renderer.hpp"

#include <algorithm>
#include <ctime>
#include <utility>

namespace vplayer::ui {

using namespace wnk::ui;
using wnk::Point;
using wnk::Rect;
using wnk::Size;
namespace input = wnk::input;
namespace render = wnk::render;

namespace {
const Palette *g_palette = nullptr;

Color rgba(uint32_t rgb, uint32_t alpha = 0xFF) { return Color::hex((rgb << 8) | (alpha & 0xFF)); }

// A thumbnail's bottom layer: its icon, or a channel logo, centred, at that size. The icon shows once
// loaded, with no grey placeholder before it (KIT-GAP(image-fade)).
View &icon_layer(View &thumb, const TileSpec &spec, Size icon, Size logo) {
    auto &layer = thumb.add<View>();
    layer.set_width(Dim::fill());
    layer.set_height(Dim::fill());
    const bool is_logo = !spec.logo_url.empty();
    if (is_logo || !spec.icon_url.empty()) {
        auto &img = layer.add<compat::FadeInImage>(is_logo ? spec.logo_url : spec.icon_url, 0.1f);
        img.set_fit(ImageFit::Contain);
        img.set_size(is_logo ? logo.w : icon.w, is_logo ? logo.h : icon.h);
        img.set_align(Align::Center, Align::Center);
    }
    return layer;
}

// The slot over it that holds the picture filling the thumbnail (empty until there is one).
View &image_slot(View &thumb) {
    auto &slot = thumb.add<View>();
    slot.set_width(Dim::fill());
    slot.set_height(Dim::fill());
    return slot;
}

// Puts the picture at `url` in the slot (in place of the one there), to fade in over the icon layer
// once loaded (KIT-GAP(image-fade)). The same URL again changes nothing.
void put_image(View &slot, View &icons, std::string &current, const std::string &url) {
    if (url == current) return;
    current = url;
    slot.clear_children();
    icons.set_opacity(1);  // until the new picture is in
    if (url.empty()) return;
    auto &img = slot.add<compat::FadeInImage>(url);
    img.set_fit(ImageFit::Cover);
    img.set_width(Dim::fill());
    img.set_height(Dim::fill());
    img.set_covers(&icons);
}
}  // namespace

void set_palette(const std::string &id) {
    const Palette &p = find_palette(id);
    g_palette = &p;
    col::background = rgba(p.background);
    col::surface = rgba(p.surface);
    col::raised = rgba(p.raised);
    col::raised_focused = rgba(p.raised_focused);
    col::text = rgba(kText);
    col::text_soft = rgba(kTextSoft);
    col::muted = rgba(kMuted);
    col::text_disabled = rgba(kTextDisabled);
    col::accent = rgba(p.accent);
    col::on_accent = rgba(p.on_accent);
    col::chip = rgba(p.background, 0xC0);
    col::scrim = rgba(mix_rgb(p.background, 0x000000, 0.5f), 0xB8);
    col::crumb = rgba(mix_rgb(kText, p.surface, 0.09f));
    col::accent_tint = rgba(mix_rgb(p.accent, p.background, 0.2f));
    col::over_thumb = rgba(mix_rgb(p.background, p.surface, 0.5f), 0xD0);
    col::panel = rgba(p.panel, 0xD9);
    col::sheet = rgba(p.panel, 0xEB);
    col::panel_mark = rgba(p.panel, 0xE6);
}

const Palette &palette() { return g_palette != nullptr ? *g_palette : palettes().front(); }

Theme make_theme() {
    Theme t;
    t.background = col::background;
    t.surface = col::surface;
    t.raised = col::raised;
    t.raised_focused = col::raised_focused;
    t.text = col::text;
    t.text_muted = col::muted;
    t.text_disabled = col::text_disabled;
    t.accent = col::accent;
    t.focus_ring = Color::hex(0xFFFFFFFF);  // white ring, as in the mockups
    t.scrim = col::scrim;
    t.placeholder = col::raised;
    t.radius = 20;
    t.ring_width = 4;
    t.ring_gap = 6;
    t.text_size = 24;
    t.small_size = 19;
    t.title_size = 40;
    return t;
}

Color tint_for(const std::string &key) {
    static constexpr Color tints[] = {
        Color::hex(0x2B3A4FFF), Color::hex(0x3B2F45FF), Color::hex(0x2F4538FF), Color::hex(0x3A3328FF),
        Color::hex(0x28343AFF), Color::hex(0x3A2830FF), Color::hex(0x2C2E3EFF), Color::hex(0x33392AFF),
    };
    uint32_t h = 2166136261u;  // FNV-1a
    for (unsigned char c : key) h = (h ^ c) * 16777619u;
    return tints[h % (sizeof tints / sizeof *tints)];
}

namespace {
std::string g_icon_dir;
}

void set_icon_dir(const std::string &dir) { g_icon_dir = dir; }

std::string icon(const char *name) { return "file://" + g_icon_dir + "/" + name + ".svg"; }

// ---- Chip -------------------------------------------------------------------------------------------

Chip::Chip(std::string text, Color background, float size, bool bold) : Label(std::move(text)) {
    set_font_size(size);
    set_bold(bold);
    set_padding(Insets::xy(size * 0.62f, size * 0.25f));
    set_background(background, size * 0.5f);
}

Size Chip::measure_content(Ui &ui, Size available) {
    Size m = Label::measure_content(ui, available);
    m.w = std::min(m.w + 2, available.w);
    return m;
}

// ---- PillTabs ---------------------------------------------------------------------------------------

class PillTabs::Tab : public View {
 public:
    Tab(std::string text, std::function<void(Ui &)> on_pick) : text_(std::move(text)), on_pick_(std::move(on_pick)) {
        set_focusable(true);
        set_focus_ring(true, kHeight / 2);
        accessible_label = text_;
    }
    static constexpr float kHeight = 50, kPadX = 28, kSize = 22;
    bool selected = false;
    float pad_x = kPadX, text_size = kSize;  // narrower when the tray is short of room (PillTabs::fit)

    // Measured in the bold face either way, so selecting a tab never shifts its neighbours.
    float label_width(Ui &ui, float size) const {
        render::TextStyle s;
        s.font = ui.theme().bold;
        s.size = size;
        return ui.renderer().measure_text(s, text_);
    }

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (e.phase == input::Phase::Press) on_pick_(ui);
        return true;
    }

 protected:
    render::TextStyle style(const Ui &ui) const {
        render::TextStyle s;
        s.font = selected ? ui.theme().bold : ui.theme().regular;
        s.size = text_size;
        s.color = selected ? col::background : col::text_soft;
        return s;
    }
    Size measure_content(Ui &ui, Size) override { return {label_width(ui, text_size) + 2 * pad_x, kHeight}; }
    void on_focus_changed(Ui &ui, bool focused) override {
        if (focused && ui.focus_source() != FocusSource::Pointer) on_pick_(ui);
    }
    void draw(Ui &ui) override {
        render::Renderer &r = ui.renderer();
        const Rect f = frame();
        if (selected) r.fill_rect(f, ui.fade(col::text), f.h / 2);
        render::TextStyle s = style(ui);
        s.color = ui.fade(s.color);
        const float w = r.measure_text(s, text_);
        const float lh = r.line_height(s);
        r.draw_text(s, {f.x + (f.w - w) / 2, f.y + (f.h - lh) / 2 + r.ascent(s)}, text_);
    }

 private:
    std::string text_;
    std::function<void(Ui &)> on_pick_;
};

namespace {
constexpr float kTabGap = 6;
constexpr float kTabMinPadX = 14, kTabMinSize = 16;  // how far fit() narrows a tab
}  // namespace

PillTabs::PillTabs(std::vector<std::string> titles, Handler on_select)
    : Row(kTabGap), on_select_(std::move(on_select)) {
    set_padding(Insets::all(6));
    set_background(col::surface, 31);
    set_focus_scope(false, true);
    for (size_t i = 0; i < titles.size(); ++i) {
        const int index = static_cast<int>(i);
        auto &t = add<Tab>(titles[i], [this, index](Ui &ui) { select(ui, index); });
        t.name = "tab." + titles[i];
        tabs_.push_back(&t);
    }
    if (!tabs_.empty()) tabs_[0]->selected = true;
}

View &PillTabs::tab(int index) { return *tabs_.at(static_cast<size_t>(index)); }

// The kit's Row never squeezes its children: tabs wider than the tray run past its right edge (the
// player panel's six tabs in Russian, German, Spanish…). Narrow every tab's padding alike to make
// them fit `width`, then, if even the least padding is too much, step their text down.
void PillTabs::fit(Ui &ui, float width) {
    if (tabs_.empty()) return;
    const float n = static_cast<float>(tabs_.size());
    const float room = width - kTabGap * (n - 1);
    const auto labels = [&](float size) {
        float w = 0;
        for (const Tab *t : tabs_) w += t->label_width(ui, size);
        return w;
    };
    float pad = Tab::kPadX, size = Tab::kSize;
    const float text = labels(size);
    if (text + 2 * pad * n > room + 0.5f) {  // a little slack: float sums of a tray that fits exactly
        pad = std::max(kTabMinPadX, (room - text) / (2 * n));
        // Text sizes round to whole device pixels: measure each step rather than scale.
        while (size > kTabMinSize && labels(size) + 2 * pad * n > room + 0.5f) size -= 1;
    }
    for (Tab *t : tabs_) {
        t->pad_x = pad;
        t->text_size = size;
    }
}

Size PillTabs::measure_content(Ui &ui, Size available) {
    fit(ui, available.w);
    return Row::measure_content(ui, available);
}

void PillTabs::layout_content(Ui &ui, const Rect &content) {
    fit(ui, content.w);
    Row::layout_content(ui, content);
}

void PillTabs::set_selected(int index) {
    if (index < 0 || index >= static_cast<int>(tabs_.size())) return;
    for (size_t i = 0; i < tabs_.size(); ++i) tabs_[i]->selected = static_cast<int>(i) == index;
    selected_ = index;
}

void PillTabs::select(Ui &ui, int index) {
    if (index == selected_) return;
    set_selected(index);
    if (on_select_) on_select_(ui, index);
}

// ---- IconButton -------------------------------------------------------------------------------------

IconButton::IconButton(std::string icon_url, std::string label, ClickHandler on_click, float size)
    : label_(std::move(label)), on_click_(std::move(on_click)) {
    set_size(size, size);
    set_background(col::surface, size / 2);
    set_focusable(true);
    set_focus_ring(true, size / 2);
    auto &img = add<ImageView>(std::move(icon_url));
    img.set_fit(ImageFit::Contain);
    img.set_size(size * 0.46f, size * 0.46f);
    img.set_align(Align::Center, Align::Center);
    img_ = &img;
}

void IconButton::set_icon(std::string icon_url) { img_->set_url(std::move(icon_url)); }

bool IconButton::on_action(Ui &ui, const input::ActionEvent &e) {
    if (e.action != input::Action::Confirm || !on_click_) return false;
    if (e.phase == input::Phase::Press) {
        ClickHandler h = on_click_;
        h(ui);
    }
    return true;
}

// ---- Tile -------------------------------------------------------------------------------------------

Tile::Tile(const TileSpec &spec) : Column(12), title_(spec.title), subtitle_(spec.subtitle) {
    set_focusable(true);
    set_focus_ring(true, 22);

    // The thumbnail, bottom up: the tint with the icon (or logo) in the middle, the picture filling it
    // (set_image), then the badges, inset by their layer's padding.
    auto &thumb = add<View>();
    thumb_ = &thumb;
    thumb.set_height(Dim::fixed(metric::tile_thumb_h));
    thumb.set_background(spec.tint, 22);
    icon_layer_ = &icon_layer(thumb, spec, Size{64, 64}, Size{220, 120});
    image_slot_ = &image_slot(thumb);
    View *chips = &thumb.add<View>();
    chips->set_width(Dim::fill());
    chips->set_height(Dim::fill());
    chips->set_padding(Insets::all(12));
    set_image(spec.image_url);
    if (!spec.badge.empty()) chips->add<Chip>(spec.badge).set_align(Align::Start, Align::Start);
    if (spec.on_menu) {
        auto &more = chips->add<IconButton>(icon("more"), tr("Options"), spec.on_menu, 44);
        more.set_background(col::over_thumb, 22);
        more.set_align(Align::End, Align::Start);
    }
    if (spec.progress >= 0) {
        // Watched so far: an accent bar on a faint track along the bottom of the thumbnail.
        const float p = std::clamp(spec.progress, 0.0f, 1.0f);
        auto &track = chips->add<Row>(0);
        track.set_width(Dim::fill());
        track.set_height(Dim::fixed(6));
        track.set_align(Align::Stretch, Align::End);
        track.set_background(Color::hex(0xFFFFFF40), 3);
        track.add<View>().set_width(Dim::fill(std::max(p, 0.001f))).set_height(Dim::fill()).set_background(col::accent, 3);
        track.add<View>().set_width(Dim::fill(std::max(1 - p, 0.001f)));
    }
    if (!spec.corner.empty()) {
        auto &c = chips->add<Chip>(spec.corner);
        c.set_align(Align::End, Align::End);
        if (spec.progress >= 0) c.set_translation({0, -14});  // above the bar
    }

    auto &text = add<Column>(4);
    auto &t = text.add<Label>(spec.title);
    t.set_bold(true);
    t.set_font_size(21);
    auto &s = text.add<Label>(spec.subtitle);
    s.set_font_size(17);
    s.set_muted(true);
}

Rect Tile::focus_bounds() const { return thumb_->frame(); }

void Tile::set_image(const std::string &url) { put_image(*image_slot_, *icon_layer_, image_url_, url); }

void Tile::on_focus_changed(Ui &, bool focused) { set_translation({0, focused ? -6.0f : 0.0f}); }

// ---- HeroCard ---------------------------------------------------------------------------------------

HeroCard::HeroCard(std::string icon_url, std::string kicker, std::string title, std::string detail, Color tint,
                   ClickHandler on_click, float title_size)
    : on_click_(std::move(on_click)) {
    // Large cards (the hero) put the icon top left and the text at the bottom; compact ones (the
    // shortcuts beside it) are too short for that and put the icon on the right instead.
    const bool compact = title_size < 40;
    set_focusable(true);
    set_focus_ring(true, 28);
    set_background(tint, 28);
    set_padding(compact ? Insets::xy(32, 26) : Insets::all(36));
    if (!icon_url.empty()) {
        auto &img = add<ImageView>(std::move(icon_url));
        img.set_fit(ImageFit::Contain);
        const float s = compact ? 52 : title_size * 1.5f;
        img.set_size(s, s);
        img.set_align(compact ? Align::End : Align::Start, compact ? Align::Center : Align::Start);
    }
    auto &text = add<Column>(compact ? 6 : 10);
    text.set_align(Align::Stretch, compact ? Align::Center : Align::End);
    if (compact) text.set_padding(Insets{0, 0, 72, 0});  // clear of the icon
    kicker_ = &text.add<Label>(std::move(kicker));
    kicker_->set_font_size(compact ? 16 : 18);
    kicker_->set_bold(true);
    kicker_->set_color(col::accent);
    title_ = &text.add<Label>(std::move(title));
    title_->set_font_size(title_size);
    title_->set_bold(true);
    detail_ = &text.add<Label>(std::move(detail));
    detail_->set_font_size(compact ? 19 : 20);
    detail_->set_color(col::text_soft);
    if (!compact) detail_->set_max_lines(2);  // the hero's longer notes (a drive the TV did not share)
}

void HeroCard::set_texts(const std::string &kicker, const std::string &title, const std::string &detail) {
    kicker_->set_text(kicker);
    title_->set_text(title);
    detail_->set_text(detail);
}

std::string HeroCard::accessible_text() const { return title_->text() + ". " + detail_->text(); }

bool HeroCard::on_action(Ui &ui, const input::ActionEvent &e) {
    if (e.action != input::Action::Confirm || !on_click_) return false;
    if (e.phase == input::Phase::Press) {
        ClickHandler h = on_click_;
        h(ui);
    }
    return true;
}

// ---- ListRow ----------------------------------------------------------------------------------------

namespace {
constexpr float kRowThumbW = 150, kRowThumbH = 84, kRowRadius = 18;
}  // namespace

ListRow::ListRow(const TileSpec &spec)
    : Row(24), title_(spec.title), subtitle_(spec.subtitle), meta_(spec.meta.empty() ? spec.corner : spec.meta) {
    set_focusable(true);
    set_focus_ring(true, kRowRadius);
    set_background(col::surface, kRowRadius);
    set_padding(Insets{6, 6, 20, 6});

    auto &thumb = add<View>();
    thumb.set_size(kRowThumbW, kRowThumbH);
    thumb.set_align(Align::Start, Align::Center);
    // The row is the surface colour already: a thumbnail without a tint of its own is a shade lighter.
    const Color c = spec.tint;
    const bool plain = c.r == col::surface.r && c.g == col::surface.g && c.b == col::surface.b;
    thumb.set_background(plain ? col::raised : c, 12);
    // Bottom up, as a Tile's: the icon (or logo), the picture (set_image), the progress bar.
    icon_layer_ = &icon_layer(thumb, spec, Size{40, 40}, Size{120, 64});
    image_slot_ = &image_slot(thumb);
    set_image(spec.image_url);
    if (spec.progress >= 0) {  // watched so far, along the thumbnail's bottom
        const float p = std::clamp(spec.progress, 0.0f, 1.0f);
        auto &track = thumb.add<Row>(0);
        track.set_width(Dim::fill());
        track.set_height(Dim::fixed(5));
        track.set_align(Align::Stretch, Align::End);
        track.set_background(Color::hex(0xFFFFFF40), 2);
        track.add<View>().set_width(Dim::fill(std::max(p, 0.001f))).set_height(Dim::fill()).set_background(col::accent, 2);
        track.add<View>().set_width(Dim::fill(std::max(1 - p, 0.001f)));
    }

    auto &text = add<Column>(6);
    text.set_width(Dim::fill());
    text.set_align(Align::Stretch, Align::Center);
    auto &t = text.add<Label>(spec.title);
    t.set_bold(true);
    t.set_font_size(22);
    auto &line = text.add<Row>(10);
    if (!spec.badge.empty()) {
        auto &b = line.add<Chip>(spec.badge, col::raised, 14);
        b.set_align(Align::Start, Align::Center);
    }
    auto &sub = line.add<Label>(spec.subtitle);
    sub.set_font_size(18);
    sub.set_muted(true);
    sub.set_width(Dim::fill());
    sub.set_align(Align::Start, Align::Center);

    if (!meta_.empty()) {
        auto &m = add<Label>(meta_);
        m.set_font_size(19);
        m.set_muted(true);
        m.set_align(Align::End, Align::Center);
    }
    if (spec.on_menu) {
        auto &more = add<IconButton>(icon("more"), tr("Options"), spec.on_menu, 44);
        more.set_background(col::raised, 22);
        more.set_align(Align::End, Align::Center);
    }
}

void ListRow::on_focus_changed(Ui &, bool focused) { set_background(focused ? col::raised_focused : col::surface, kRowRadius); }

void ListRow::set_image(const std::string &url) { put_image(*image_slot_, *icon_layer_, image_url_, url); }

void set_thumbnail(View *cell, const std::string &url) {
    if (auto *t = dynamic_cast<Tile *>(cell)) {
        t->set_image(url);
    } else if (auto *r = dynamic_cast<ListRow *>(cell)) {
        r->set_image(url);
    }
}

// ---- ItemsView --------------------------------------------------------------------------------------

ItemsView::ItemsView(const std::string &prefix) {
    auto make = [this](MenuGrid *g) {
        g->set_content_padding(Insets{12, 20, 12, 12});
        g->on_activate = [this](Ui &ui, size_t i) {
            if (on_activate) on_activate(ui, i);
        };
        g->has_menu = [this](size_t i) { return has_menu && has_menu(i); };
        g->on_menu = [this](Ui &ui, size_t i) {
            if (on_menu) on_menu(ui, i);
        };
    };
    grid_ = &add<MenuGrid>(Axis::Vertical, 5, Size{metric::tile_w, metric::tile_h}, metric::tile_gap);
    grid_->name = prefix + ".grid";
    make(grid_);
    list_ = &add<MenuGrid>(Axis::Vertical, 1, Size{metric::list_w, metric::list_row_h}, 12);
    list_->name = prefix + ".list";
    make(list_);
    list_->set_visible(false);
}

CollectionView::Factory ItemsView::factory() {
    const bool list = list_mode_;
    return [this, list](Ui &, size_t i) -> std::unique_ptr<View> {
        const TileSpec t = specs_(i);
        if (list) return std::make_unique<ListRow>(t);
        return std::make_unique<Tile>(t);
    };
}

void ItemsView::set_specs(size_t count, Specs specs) {
    count_ = count;
    specs_ = std::move(specs);
    active()->set_items(count_, count_ == 0 ? CollectionView::Factory{} : factory());
}

void ItemsView::set_specs(Ui &ui, size_t count, Specs specs, bool list) {
    if (list == list_mode_) {
        set_specs(count, std::move(specs));
        return;
    }
    count_ = count;
    specs_ = std::move(specs);
    switch_to(ui, list);
}

void ItemsView::set_list(Ui &ui, bool list) {
    if (list != list_mode_) switch_to(ui, list);
}

void ItemsView::switch_to(Ui &ui, bool list) {
    MenuGrid *from = active();
    const bool had = ui.has_focus_within(from);
    const size_t at = from->focused_index();
    list_mode_ = list;
    MenuGrid *to = active();
    to->set_visible(true);
    to->set_items(count_, count_ == 0 ? CollectionView::Factory{} : factory());
    // Focus moves into the new view before the old one empties (an empty one would let it fall to
    // the top bar, and a tab taking focus switches pages).
    if (had && count_ > 0) to->focus_index(ui, std::min(at, count_ - 1));
    from->set_items(0, {});
    from->set_visible(false);
}

// ---- ViewControls -----------------------------------------------------------------------------------

namespace {
const char *const kSortWords[] = {"name", "newest", "oldest"};
}

// A round-ended button: the sort icon and the current order's name.
class ViewControls::SortButton : public Row {
 public:
    SortButton(std::function<void(Ui &)> on_click) : Row(10), on_click_(std::move(on_click)) {
        set_height(Dim::fixed(56));
        set_padding(Insets::xy(22, 0));
        set_background(col::surface, 28);
        set_focusable(true);
        set_focus_ring(true, 28);
        auto &img = add<ImageView>(icon("sort"));
        img.set_fit(ImageFit::Contain);
        img.set_size(24, 24);
        img.set_align(Align::Start, Align::Center);
        label_ = &add<Chip>("", Color::hex(0x00000000), 20, true);
        label_->set_padding(Insets::all(0));
        label_->set_align(Align::Start, Align::Center);
    }
    void set_text(const std::string &t) {
        label_->set_text(t);
        accessible_label = tr("Sort: {order}", {{"order", t}});
    }
    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Confirm) return false;
        if (e.phase == input::Phase::Press) on_click_(ui);
        return true;
    }

 private:
    std::function<void(Ui &)> on_click_;
    Chip *label_ = nullptr;
};

ViewControls::ViewControls(std::string key, Handler on_change, std::vector<std::string> sort_names)
    : Row(12), key_(std::move(key)), on_change_(std::move(on_change)), names_(std::move(sort_names)) {
    if (names_.size() < 3) names_ = {tr("Name"), tr("Newest"), tr("Oldest")};
    set_align(Align::End, Align::Center);
    sort_btn_ = &add<SortButton>([this](Ui &ui) { cycle_sort(ui); });
    sort_btn_->set_align(Align::Start, Align::Center);
    sort_btn_->name = key_ + ".sort";
    view_btn_ = &add<IconButton>(icon("list"), tr("List view"), [this](Ui &ui) { toggle_view(ui); }, 56);
    view_btn_->set_align(Align::Start, Align::Center);
    view_btn_->name = key_ + ".view";
    refresh();
}

void ViewControls::refresh() {
    view_btn_->set_icon(icon(list_ ? "grid" : "list"));
    view_btn_->set_label(list_ ? tr("Grid view") : tr("List view"));
    sort_btn_->set_text(names_[static_cast<size_t>(sort_)]);
    sort_btn_->set_visible(dates_);
}

void ViewControls::set_state(bool list, SortMode sort) {
    list_ = list;
    sort_ = sort;
    refresh();
}

void ViewControls::set_dates_available(bool on) {
    if (on == dates_) return;
    // The sort button going away while it has focus: the view button takes it.
    if (!on) {
        if (Ui *u = ui(); u != nullptr && u->is_focused(sort_btn_)) u->focus(view_btn_);
    }
    dates_ = on;
    refresh();
}

void ViewControls::changed(Ui &ui) {
    refresh();
    WNK_LOGI("ui", "%s view %s sort %s", key_.c_str(), list_ ? "list" : "grid", kSortWords[static_cast<int>(effective_sort())]);
    if (on_change_) on_change_(ui, list_, sort_);
}

void ViewControls::toggle_view(Ui &ui) {
    list_ = !list_;
    changed(ui);
}

void ViewControls::cycle_sort(Ui &ui) {
    if (!dates_) {
        ui.toast(tr("These items have no dates: they stay in name order."));
        return;
    }
    sort_ = static_cast<SortMode>((static_cast<int>(sort_) + 1) % 3);
    changed(ui);
}

bool ViewControls::handle_key(Ui &ui, const input::ActionEvent &e) {
    if (e.action != input::Action::Green && e.action != input::Action::Yellow) return false;
    if (e.phase == input::Phase::Press) {
        if (e.action == input::Action::Green) {
            toggle_view(ui);
        } else {
            cycle_sort(ui);
        }
    }
    return true;
}

bool MenuGrid::on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) {
    using wnk::input::Action;
    using wnk::input::Phase;
    if (e.action != Action::Confirm || !on_menu || !has_menu) {
        if (e.action != Action::Confirm) held_ = -1;  // focus moves on: no hold
        return CollectionView::on_action(ui, e);
    }
    const size_t index = focused_index();
    if (!has_menu(index) || !ui.has_focus_within(this)) {
        held_ = -1;
        return CollectionView::on_action(ui, e);
    }
    if (e.phase == Phase::Press) {
        held_ = static_cast<long>(index);
        held_since_ = std::chrono::steady_clock::now();
        pressed_ms_ = e.source.time_ms;
        fired_ = false;
        return true;
    }
    if (e.phase == Phase::Repeat) {  // the key repeats while held: the hold is timed here
        if (held_ == static_cast<long>(index) && !fired_ &&
            std::chrono::steady_clock::now() - held_since_ >= std::chrono::milliseconds(600)) {
            fired_ = true;
            on_menu(ui, index);
        }
        return true;
    }
    // Release: a short press opens the item; after a hold the options are open already. A pointer's
    // long click arrives whole at the release (press stamped with the time the button went down).
    const bool mine = held_ == static_cast<long>(index) && !fired_;
    const bool long_click = mine && pressed_ms_ != 0 && e.source.time_ms >= pressed_ms_ + 600;
    held_ = -1;
    if (long_click) {
        on_menu(ui, index);
    } else if (mine && on_activate) {
        on_activate(ui, index);
    }
    return true;
}

// ---- SplashCover ------------------------------------------------------------------------------------

SplashCover::SplashCover() {
    set_width(Dim::fill());
    set_height(Dim::fill());
    set_background(render::kBlack);
    set_focusable(true);
    set_focus_ring(false);
    name = "splash.cover";
}

bool SplashCover::on_action(Ui &ui, const input::ActionEvent &e) {
    // Exit and Home stay the shell's and the TV's.
    if (e.action == input::Action::Exit || e.action == input::Action::Home) return false;
    if (e.action == input::Action::Back && e.phase == input::Phase::Press && on_back) {
        auto back = on_back;  // it may hide or remove the cover
        back(ui);
    }
    return true;
}

// ---- ScreenClock ----------------------------------------------------------------------------------------

ScreenClock::ScreenClock() {
    set_width(Dim::fill());
    set_height(Dim::fill());
    set_visible(false);
    name = "screen.clock";
}

void ScreenClock::set_look(const UiClock &look) {
    if (look != look_) minute_ = -1;  // the format may differ
    look_ = look;
    set_visible(look_.mode != UiClock::Off);
}

void ScreenClock::update(Ui &ui, float dt) {
    View::update(ui, dt);
    if (look_.mode == UiClock::Off) return;
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    const int minute = tm.tm_yday * 1440 + tm.tm_hour * 60 + tm.tm_min;
    if (minute == minute_) return;
    minute_ = minute;
    text_ = format_clock(tm.tm_hour, tm.tm_min, look_.leading_zero, look_.ampm);
}

void ScreenClock::draw(Ui &ui) {
    if (look_.mode == UiClock::Off || text_.empty()) return;
    render::Renderer &r = ui.renderer();
    render::TextStyle ts;
    ts.font = ui.theme().bold != render::kNoFont ? ui.theme().bold : ui.theme().regular;
    ts.size = ui_clock_px(look_.size);
    const Color colour = look_.mode == UiClock::Accent ? col::accent : col::text;
    ts.color = ui.fade(colour.with_alpha(colour.a * std::clamp(look_.opacity(), 0.1f, 1.0f)));
    // Inter's digits stand 0.727 em above the baseline; the free band at the top or bottom keeps them.
    const float cap_h = ts.size * 0.727f;
    // From the screen's corner, whatever padding the screen holding it has.
    const Rect a = ui.root().frame();
    const float baseline = a.y + ui_clock_baseline(look_.bottom, look_.margin_y, cap_h, a.h);
    const float mx = static_cast<float>(std::clamp(look_.margin_x, kUiClockMinMargin, 200));
    const float x = look_.right ? a.x + a.w - mx - r.measure_text(ts, text_) : a.x + mx;
    r.draw_text(ts, {x, baseline}, text_);
}

}  // namespace vplayer::ui
