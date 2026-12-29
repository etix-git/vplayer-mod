// SPDX-License-Identifier: GPL-3.0-or-later
//
// VPlayer's look (the 10-foot redesign: a side navigation rail, bright bold text, opaque surfaces, focus
// as a solid white fill) as a kit Theme plus the handful of components the screens are built from. Everything is in the kit's logical
// 1920x1080 units.
#pragma once

#include "clock_look.hpp"
#include "kit_compat/choice_measure.hpp"
#include "library.hpp"
#include "tr.hpp"
#include "ui/palette.hpp"

#include "wnk/input/input.hpp"
#include "wnk/render/color.hpp"
#include "wnk/render/renderer.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/anim.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/ui.hpp"
#include "wnk/ui/widgets.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vplayer::ui {

using wnk::render::Color;

// Back twice within this long leaves: the app from its home screen, playback from the player (as the
// kit's shell has it). The first Back says so in a toast shown this long.
inline constexpr uint32_t kDoubleBackMs = 1500;

// ---- design tokens ---------------------------------------------------------------------------------
// The colour theme's (ui/palette.hpp), set once by set_palette, set_text_colour and set_backdrop before
// the UI is built: views take them when they are made. The defaults are the default theme's.
namespace col {
inline Color background = Color::hex(0x0B0B0FFF);
inline Color surface = Color::hex(0x17171FFF);      // cards, the navigation rail, icon buttons
inline Color raised = Color::hex(0x22222CFF);
inline Color raised_focused = Color::hex(0x2B2B37FF);  // the current section in the rail
inline Color text = Color::hex(0xFFFFFFFF);
inline Color text_soft = Color::hex(0xECECF2FF);    // idle navigation items
inline Color muted = Color::hex(0xD4D4DEFF);        // secondary lines, 13:1 on background
inline Color text_disabled = Color::hex(0x6A6A78FF);
inline Color accent = Color::hex(0xFF8A00FF);
inline Color on_accent = Color::hex(0x121212FF);
inline Color chip = Color::hex(0x0B0B0FFF);         // badges over thumbnails
inline Color scrim = Color::hex(0x050507B8);        // behind dialogs, see-through
inline Color crumb = Color::hex(0x2B2B37FF);        // the current breadcrumb segment
inline Color accent_tint = Color::hex(0x3A2410FF);  // a warm tint of the accent (folders, lists)
inline Color over_thumb = Color::hex(0x0B0B0FFF);   // the options button over a thumbnail
inline Color panel = Color::hex(0x121216FF);        // the player's control band and titles (opaque)
inline Color sheet = Color::hex(0x17171FFF);        // the player's panel (tabs and settings, opaque)
inline Color panel_mark = Color::hex(0x121216FF);   // a chapter mark on the seek bar
inline Color focus = Color::hex(0xFFFFFFFF);        // the focus's fill, at its opacity (set_focus)
inline Color focus_ring = Color::hex(0xFFFFFFFF);   // the ring round buttons: at least half opaque
inline Color on_focus = Color::hex(0x0B0B0FFF);     // text and marks on the focus's fill
inline Color on_focus_soft = Color::hex(0x3A3A46FF);  // second lines on it
inline Color rail = Color::hex(0x121216FF);         // the navigation rail (clear with the accents)
inline Color glass_border = Color::hex(0xFFFFFF00);  // the hairline round glass cards (accents only)
}  // namespace col

// Sets the colours above from the theme with that id (the default for an unknown one). Before the UI
// is made: make_theme and the views read them.
void set_palette(const std::string &id);
// The theme set.
const Palette &palette();
// The text's colour (palette.hpp text_colours; white for an unknown id): col::text and its shades.
void set_text_colour(const std::string &id);
const TextColour &text_colour();
// The background: solid, or the theme's accents behind the screens (Backdrop) with glass cards, rows
// and rail. The player's panels, dialogs and toasts stay solid either way.
void set_backdrop(bool solid);
bool glass_look();  // the accents are on
// A glass card's hairline, round `frame` (nothing with a solid background).
void draw_glass_edge(wnk::ui::Ui &ui, const wnk::Rect &frame, float radius);
// The accents' picture (ui/backdrop.hpp render_backdrop: w×h RGBA), made on a worker. Main thread:
// the Backdrops show it from the next frame.
void set_backdrop_picture(std::vector<uint8_t> rgba, int w, int h);
// The focus's colour (palette.hpp focus_colours; white for an unknown id) and transparency (0..90 %):
// col::focus and the text on it. After set_palette (the text is picked against its surface). Before the
// UI is made, for make_theme; later, apply_focus puts them into the running UI.
void set_focus(const std::string &id, int transparency);
// The focus's colour and transparency set.
const FocusColour &focus_colour();
int focus_transparency();
// The icons on the focus's fill: their "-dark" files under dark text, the plain (white) ones under
// white text (a dark focus colour).
inline const char *on_focus_icons() { return col::on_focus.r > 0.5f ? "" : "-dark"; }
// Into the running UI (KIT-GAP(live-theme)): the kit's rows and rings draw in it at once, the app's
// own buttons and rows the next time they take the focus.
void apply_focus(wnk::ui::Ui &ui);

namespace metric {
inline constexpr float screen_x = 96, screen_y = 56;  // TV-safe margins
inline constexpr float top_bar_h = 72;               // a page's title row
inline constexpr float rail_w = 380;                 // the navigation rail
inline constexpr float tile_w = 316, tile_h = 306, tile_thumb_h = 186, tile_gap = 28;
inline constexpr float list_row_h = 104;
inline constexpr int grid_columns = 4;                       // beside the rail                       // a row of the list view
inline constexpr float list_w = 1920 - rail_w - 64 - screen_x - 24;  // the content area beside the rail
}  // namespace metric

wnk::ui::Theme make_theme();

// Muted tints for thumbnail placeholders, picked from a name so a file keeps its colour.
Color tint_for(const std::string &key);

// "file:///<app>/icons/<name>.svg"; set_icon_dir once at start.
void set_icon_dir(const std::string &dir);
std::string icon(const char *name);

// ---- components ------------------------------------------------------------------------------------

// A label with a rounded background: format badges over thumbnails, breadcrumb segments.
class Chip : public wnk::ui::Label {
 public:
    explicit Chip(std::string text, Color background = col::chip, float size = 16, bool bold = true);

 protected:
    // A little slack: layout can hand the label a frame a hair narrower than its measured text, and
    // Label then ellipsises a word that fits ("Movi…").
    wnk::Size measure_content(wnk::ui::Ui &ui, wnk::Size available) override;
};

// Pill-shaped tabs in a rounded tray. Moving focus onto a tab selects it (as the kit's Tabs do);
// OK or a click selects it too.
class PillTabs : public wnk::ui::Row {
 public:
    using Handler = std::function<void(wnk::ui::Ui &, int)>;
    PillTabs(std::vector<std::string> titles, Handler on_select);
    void set_selected(int index);  // no handler call
    int selected() const { return selected_; }
    View &tab(int index);

 private:
    class Tab;
    void select(wnk::ui::Ui &ui, int index);
    std::vector<Tab *> tabs_;
    int selected_ = 0;
    Handler on_select_;
};

// Tabs down the side of a panel (the player's): the selected one has a dark fill and an accent bar on
// its edge, the focused one is solid white. Moving focus onto a tab selects it; OK does too.
// With `icons` (one per tab, "tab-audio": tab-audio.svg, -dark and -accent, as NavRail's), set_mode
// shows them beside the titles or instead of them.
class SideTabs : public wnk::ui::Column {
 public:
    using Handler = std::function<void(wnk::ui::Ui &, int)>;
    enum Mode { Text = 0, Icons, IconsText };
    SideTabs(std::vector<std::string> titles, Handler on_select, std::vector<std::string> icons = {});
    void set_selected(int index);  // no handler call
    int selected() const { return selected_; }
    View &tab(int index);
    void set_mode(int mode);  // a Mode; Text without icons

 private:
    class Tab;
    void select(wnk::ui::Ui &ui, int index);
    std::vector<Tab *> tabs_;
    int selected_ = 0;
    Handler on_select_;
};

// A round button holding one icon (search, settings).
class IconButton : public wnk::ui::View {
 public:
    IconButton(std::string icon_url, std::string label, wnk::ui::ClickHandler on_click, float size = 56);
    std::string accessible_text() const override { return label_; }
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void set_icon(std::string icon_url);
    void set_label(std::string label) { label_ = std::move(label); }
    // Another diameter: the button, its focus ring and its icon (the background's radius is the
    // caller's, with its colour: set_background).
    void set_button_size(float size);

 private:
    std::string label_;
    wnk::ui::ClickHandler on_click_;
    wnk::ui::ImageView *img_ = nullptr;
};

// What a tile shows: a rounded thumbnail (a tint with an icon until real thumbnails exist), badges,
// a title and a line under it.
struct TileSpec {
    std::string title;
    std::string subtitle;
    std::string icon_url;      // centred in the thumbnail; empty for none
    std::string image_url;     // fills the thumbnail (a video frame, an album cover), over the icon once loaded
    std::string logo_url;      // a channel logo: large, whole, centred on the tint; replaces the icon
    Color tint = col::surface;
    std::string badge;         // top left, e.g. "MKV"
    std::string corner;        // bottom right, e.g. "4.2 GB"
    std::string meta;          // list view: the right-hand column ("12 Mar 2026 · 4.2 GB"); tiles ignore it
    float progress = -1;       // how far it was watched, 0..1: a bar along the bottom; < 0 for none
    bool watched = false;      // played to its end: a "Watched" chip (bottom left; beside the badge in a list)
    // Options for this item (edit, delete): a "⋮" button at the top right, for the pointer; on a
    // MenuGrid, holding OK on the tile opens them too.
    wnk::ui::ClickHandler on_menu;
};

// A grid whose items may have options (has_menu says which): on those, a short OK opens the item when
// it is released, and a long one (0.6 s) opens the options instead: a held key fires on its repeats,
// a pointer's long click at its release (the press carries the time the button went down). The tile's
// three-dots button takes the pointer's clicks for the options too.
class MenuGrid : public wnk::ui::CollectionView {
 public:
    using CollectionView::CollectionView;
    std::function<bool(size_t)> has_menu;
    std::function<void(wnk::ui::Ui &, size_t)> on_menu;

 protected:
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;

 private:
    long held_ = -1;  // the item OK went down on, while it is held
    std::chrono::steady_clock::time_point held_since_{};
    uint32_t pressed_ms_ = 0;  // the press's own time (a pointer click's press comes at its release)
    bool fired_ = false;  // the options opened for this hold
};

// A focusable media tile for grids and rails. Focus lifts it slightly and rings the thumbnail.
class Tile : public wnk::ui::Column {
 public:
    explicit Tile(const TileSpec &spec);
    wnk::Rect focus_bounds() const override;
    std::string accessible_text() const override { return title_ + ", " + subtitle_; }
    // Fills the thumbnail with the picture at `url` (TileSpec::image_url), fading it in over the icon
    // once it is loaded; the same URL again changes nothing, an empty one leaves the icon.
    void set_image(const std::string &url);

 protected:
    void on_focus_changed(wnk::ui::Ui &ui, bool focused) override;

 private:
    View *thumb_ = nullptr;
    View *icon_layer_ = nullptr, *image_slot_ = nullptr;
    std::string image_url_;
    std::string title_, subtitle_;
};

// The list view's row for the same TileSpec: a small thumbnail, the title and the line under it (the
// badge before it), `meta` (else `corner`) on the right, the options button. Focus turns it solid white.
class ListRow : public wnk::ui::Row {
 public:
    explicit ListRow(const TileSpec &spec);
    std::string accessible_text() const override { return title_ + ", " + subtitle_ + (meta_.empty() ? "" : ", " + meta_); }
    void set_image(const std::string &url);  // as Tile::set_image

 protected:
    void on_focus_changed(wnk::ui::Ui &ui, bool focused) override;
    void draw_over(wnk::ui::Ui &ui) override;  // the glass edge, when not focused

 private:
    bool focused_ = false;
    View *icon_layer_ = nullptr, *image_slot_ = nullptr;
    std::string image_url_;
    std::string title_, subtitle_, meta_;
    wnk::ui::Label *title_label_ = nullptr, *sub_label_ = nullptr, *meta_label_ = nullptr;
    Chip *badge_ = nullptr;
};

// The picture of a cell an ItemsView or a rail made (a Tile or a ListRow), changed in place: a new
// thumbnail for a tile on screen, without making the tiles again. Other views are left alone.
void set_thumbnail(wnk::ui::View *cell, const std::string &url);

// A page's items as the tile grid or as a list (one or the other shows): two MenuGrids (the kit's
// CollectionView keeps its columns and cell size), the items built from TileSpecs by either. Switching
// keeps the items and the focused index. Names: "<prefix>.grid" and "<prefix>.list".
class ItemsView : public wnk::ui::View {
 public:
    using Specs = std::function<TileSpec(size_t)>;
    explicit ItemsView(const std::string &prefix);

    void set_specs(size_t count, Specs specs);
    // New items and the mode together (the old items are not built again in the new mode).
    void set_specs(wnk::ui::Ui &ui, size_t count, Specs specs, bool list);
    std::function<void(wnk::ui::Ui &, size_t)> on_activate;
    std::function<bool(size_t)> has_menu;
    std::function<void(wnk::ui::Ui &, size_t)> on_menu;

    size_t count() const { return count_; }
    size_t focused_index() const { return active()->focused_index(); }
    bool focus_index(wnk::ui::Ui &ui, size_t index) { return active()->focus_index(ui, index); }
    bool is_list() const { return list_mode_; }
    void set_list(wnk::ui::Ui &ui, bool list);
    // The collection showing (for has_focus_within and the like).
    wnk::ui::View *active_view() { return active(); }
    const wnk::ui::CollectionView &collection() const { return *active(); }  // its live cells

 private:
    MenuGrid *active() const { return list_mode_ ? list_ : grid_; }
    wnk::ui::CollectionView::Factory factory();
    void switch_to(wnk::ui::Ui &ui, bool list);

    MenuGrid *grid_ = nullptr, *list_ = nullptr;
    bool list_mode_ = false;
    size_t count_ = 0;
    Specs specs_;
};

// A page header's view controls: the sort order and a List | Grid switch (hidden where the items have no
// dates). The remote: Green switches the view, Yellow the sort (handle_key, from the page).
class ViewControls : public wnk::ui::Row {
 public:
    using Handler = std::function<void(wnk::ui::Ui &, bool list, SortMode sort)>;
    // `key` names the screen in the log; `sort_names`: the three modes' labels.
    ViewControls(std::string key, Handler on_change,
                 std::vector<std::string> sort_names = {tr("Name"), tr("Newest"), tr("Oldest")});
    void set_state(bool list, SortMode sort);
    void set_dates_available(bool on);
    bool dates_available() const { return dates_; }
    bool list() const { return list_; }
    SortMode sort() const { return sort_; }
    // The sort that applies: the chosen one where there are dates, else by name.
    SortMode effective_sort() const { return dates_ ? sort_ : SortMode::Name; }
    void toggle_view(wnk::ui::Ui &ui);
    void cycle_sort(wnk::ui::Ui &ui);
    // Green and Yellow: true when it was one of them (consumed).
    bool handle_key(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e);

 private:
    class SortButton;
    void refresh();
    void changed(wnk::ui::Ui &ui);

    std::string key_;
    Handler on_change_;
    std::vector<std::string> names_;
    bool list_ = false, dates_ = true;
    SortMode sort_ = SortMode::Name;
    IconButton *view_btn_ = nullptr;  // shows the other view: the grid icon in the list, the list icon in the grid
    SortButton *sort_btn_ = nullptr;
};

// A large focusable card: an icon, a small coloured kicker line, a big title and a detail line.
class HeroCard : public wnk::ui::View {
 public:
    HeroCard(std::string icon_url, std::string kicker, std::string title, std::string detail, Color tint,
             wnk::ui::ClickHandler on_click, float title_size = 44);
    void set_texts(const std::string &kicker, const std::string &title, const std::string &detail);
    std::string accessible_text() const override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;

 protected:
    void draw_over(wnk::ui::Ui &ui) override;  // the glass edge

 private:
    wnk::ui::Label *kicker_, *title_, *detail_;
    wnk::ui::ClickHandler on_click_;
};

// A rounded button with an optional icon ("play": btn-play.svg, and btn-play-dark.svg on the white
// fill) and a label. Focus is a solid white fill with dark text.
class PillButton : public wnk::ui::Row {
 public:
    PillButton(std::string icon, std::string label, wnk::ui::ClickHandler on_click, float height = 80);
    std::string accessible_text() const override { return text_; }
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;

 protected:
    void on_focus_changed(wnk::ui::Ui &ui, bool focused) override;

 private:
    std::string icon_, text_;
    wnk::ui::ClickHandler on_click_;
    wnk::ui::ImageView *img_ = nullptr;
    wnk::ui::Label *label_ = nullptr;
    float radius_;
};

// A card for one way into media (a drive, network shares, a stream): an icon on an accent tint, a
// title and a line under it. Focus is a solid white fill with dark text.
class SourceCard : public wnk::ui::Row {
 public:
    SourceCard(std::string icon_url, std::string title, std::string detail, wnk::ui::ClickHandler on_click);
    void set_texts(const std::string &title, const std::string &detail);
    std::string accessible_text() const override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;

 protected:
    void on_focus_changed(wnk::ui::Ui &ui, bool focused) override;
    void draw_over(wnk::ui::Ui &ui) override;  // the glass edge, when not focused

 private:
    wnk::ui::Label *title_ = nullptr, *detail_ = nullptr;
    wnk::ui::ClickHandler on_click_;
    bool focused_ = false;
};

// A page's header: the title row (the crumbs: the way to here, then where you are as a large title) and
// under it the tools row (the count on the left; the page adds its controls, which go to the right).
struct PageHeader {
    wnk::ui::Row *crumbs = nullptr;
    wnk::ui::Label *count = nullptr;
    wnk::ui::Row *tools = nullptr;
};
PageHeader add_page_header(wnk::ui::View &parent);
// A crumb: the last is the page's title, the ones before it smaller; and the chevron between them.
void add_crumb(wnk::ui::Row &crumbs, const std::string &text, bool last);
void add_crumb_chevron(wnk::ui::Row &crumbs);

// A Choice that measures its options once (KIT-GAP(choice-measure)); without it, wnk::ui::Choice.
using CachedChoice = compat::CachedChoice;

// A Choice of colours: a round swatch of the one picked before its name.
class ColourChoice : public CachedChoice {
 public:
    using Pick = std::function<void(wnk::ui::Ui &, int)>;  // the index picked
    ColourChoice(std::string label, std::vector<std::string> names, std::vector<uint32_t> rgbs, int selected, Pick on_pick);

 protected:
    static constexpr float kSwatch = 28, kGap = 14;
    void draw_value(wnk::ui::Ui &ui, const wnk::Rect &area) override;
    float value_width(wnk::ui::Ui &ui) const override { return CachedChoice::value_width(ui) + kSwatch + kGap; }

 private:
    std::vector<uint32_t> rgbs_;
};

// The time of day in a corner of a screen (UiClock, Settings → Clock): top right on the pages' title
// row (inside the safe margins), or in the band at another corner, in the interface's font and its
// white or accent colour. Over the whole screen, never
// focused; it draws nothing when off. A new minute changes what is drawn, and the idle shell presents
// that frame.
class ScreenClock : public wnk::ui::View {
 public:
    ScreenClock();
    void set_look(const UiClock &look);
    const std::string &text() const { return text_; }
    void update(wnk::ui::Ui &ui, float dt) override;
    void draw(wnk::ui::Ui &ui) override;

 private:
    UiClock look_;
    std::string text_;
    int minute_ = -1;  // the minute of the year text_ was made for; -1: make it again
};

// A view with the glass hairline round it (Settings' panel), when the accents are on.
class GlassPanel : public wnk::ui::View {
 protected:
    void draw_over(wnk::ui::Ui &ui) override;
};

// The theme's accents behind a screen (Solid background off), under everything else on it: the picture
// set_backdrop_picture got, stretched over the whole screen (whatever the screen's padding) and fading
// in when it first comes. Until then, and with a solid background, it draws nothing.
class Backdrop : public wnk::ui::View {
 public:
    Backdrop();
    void update(wnk::ui::Ui &ui, float dt) override;

 protected:
    void draw(wnk::ui::Ui &ui) override;

 private:
    wnk::ui::Smoothed shown_;  // percent
};

// How high the interface font's digits stand above the baseline, as a share of the text size
// (font_catalog.hpp clock_digit_height): ScreenClock places them by it. Inter's 0.727 until set;
// before the UI is made.
void set_digit_height(float share);

// A static black screen (no logo) over the whole screen, for a player another app started: before it
// opens (instead of Pylon's home) and after it closes, until the app quits. Focused, it takes every key
// but Exit and Home; Back runs on_back.
class SplashCover : public wnk::ui::View {
 public:
    SplashCover();
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    std::function<void(wnk::ui::Ui &)> on_back;
};

}  // namespace vplayer::ui
