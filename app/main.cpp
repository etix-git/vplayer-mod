// SPDX-License-Identifier: GPL-3.0-or-later
//
// VPlayer: libVLC on LG webOS, on the webos-native-app-kit app shell.
// Design: ../docs/RESEARCH.md. Plan: ../docs/ROADMAP.md. Look: the approved mockups
// (claude.ai/artifact/G2ZZQ1qBnYBgtGmEU6NAQ6), built from ui/theme.hpp.
//
// The main screen is a top bar (logo, tabs, search, settings) over one page per tab. libVLC starts
// on a worker while the UI comes up; Settings shows what it reported.
#include "wnk/storage/secret.hpp"
#include "ui/dialogs.hpp"
#include "app_settings.hpp"
#include "library.hpp"
#include "music_page.hpp"
#include "videos_page.hpp"
#include "network_page.hpp"
#include "playlists_page.hpp"
#include "prefs_copy.hpp"
#include "default_player.hpp"
#include "font_catalog.hpp"
#include "image_viewer.hpp"
#include "kit_compat/key_filter.hpp"
#include "kit_compat/ui_private.hpp"
#include "root_usb.hpp"
#include "search.hpp"
#include "subtitle_encoding.hpp"
#include "thumbnails.hpp"
#include "toast_place.hpp"
#include "tr.hpp"
#include "pages.hpp"
#include "pip.hpp"
#include "player/hw_playback.hpp"
#include "player/player_screen.hpp"
#include "ui/backdrop.hpp"
#include "ui/font_screen.hpp"
#include "ui/nav_rail.hpp"
#include "ui/settings_screen.hpp"
#include "ui/theme.hpp"
#include "vlc_dialogs.hpp"
#include "vlc_engine.hpp"

#include "wnk/app/app.hpp"
#include "wnk/async/async.hpp"
#include "wnk/log.hpp"
#include "wnk/media/device_caps.hpp"
#include "wnk/platform/process.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/navigation.hpp"
#include "wnk/ui/widgets.hpp"

#include <SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/resource.h>
#include <sys/stat.h>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace {

using namespace wnk::ui;
using vplayer::Tab;
using vplayer::tr;
namespace vui = vplayer::ui;
namespace input = wnk::input;

constexpr const char *kCat = "vplayer";

// Picture in picture (pip.hpp): the window takes the pointer in the box only and leaves the remote to
// the app below (in the box), or takes both on the whole screen.
void set_pip_window(bool in_box, const wnk::Rect &box) {
    SDL_SetHint("SDL_WEBOS_SURFACE_PROPS", in_box ? "needFocus=false" : "needFocus=true");
    SDL_SetHint("SDL_WEBOS_INPUT_REGION", in_box ? vplayer::pip::region(box).c_str() : "");
}

// The window got the focus (an SDL event watch sets it, on_frame reads it): in the box, the remote goes
// back to the app below.
std::atomic<bool> pip_focus_gained{false};
int watch_pip_focus(void *, SDL_Event *ev) {
    if (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_FOCUS_GAINED) pip_focus_gained = true;
    return 0;
}

// KIT-GAP(resource-taken): another app's media took the TV's sound or picture from the player's pipeline, or
// gave them back (pip::media_change, from the kit's Starfish log lines; on_frame reads it): in the box, the
// player pauses, and plays on only once they are back.
std::atomic<int> pip_media{0};  // the last change: 1 the sound taken, 2 the picture too; -1, -2 given back
class MediaSink final : public wnk::log::Sink {
 public:
    void write(const wnk::log::Record &r, const std::string &) override {
        if (const auto c = vplayer::pip::media_change(r.category, r.message))
            pip_media = (c->picture ? 2 : 1) * (c->taken ? 1 : -1);
    }
};

// What picture in picture watches, once it starts: the window's focus and the pipeline's resources.
void watch_pip() {
    SDL_AddEventWatch(watch_pip_focus, nullptr);
    if (auto *log = wnk::log::default_logger()) log->add_sink(std::make_unique<MediaSink>());
}

// Core dumps: off unless a launch asks for them. The TV's core_pattern is "core": the file goes into
// the process's folder, the app's own, where four crashes left 1.5 GB (sparse, 233 MB on the disk)
// that reinstalling keeps; in place of the system player (scripts/default-player.sh) that folder is
// read-only. Only the soft limit changes: {"coreDump": true} can raise it again without root.
bool core_dumps_on = true;  // as the launcher left the limit, until main() lowers it

bool set_core_dumps(bool on) {
    rlimit rl{};
    if (getrlimit(RLIMIT_CORE, &rl) != 0) return false;
    rl.rlim_cur = on ? rl.rlim_max : 0;
    if (setrlimit(RLIMIT_CORE, &rl) != 0) return false;
    core_dumps_on = on;
    return true;
}

// A writable folder of the app's own (`name` under its state folder; /tmp when that is not writable),
// created; empty when none is. `app_dir` and `app_id`: the launch's.
std::string app_dir_for(const std::string &app_dir, const std::string &app_id, const std::string &name) {
    std::vector<std::string> dirs;
    if constexpr (wnk::platform::kIsWebOS) {
        dirs.push_back(app_dir + "/.wnk-state/" + name);
        dirs.push_back("/tmp/" + app_id + "/" + name);
    } else {
        const char *xdg = std::getenv("XDG_CACHE_HOME");
        const char *home = std::getenv("HOME");
        const std::string base = xdg && xdg[0] == '/' ? xdg : home ? std::string(home) + "/.cache" : "/tmp";
        dirs.push_back(base + "/" + app_id + "/" + name);
    }
    for (const auto &d : dirs) {
        for (size_t i = 1; i != std::string::npos; i = d.find('/', i + 1)) ::mkdir(d.substr(0, i).c_str(), 0755);
        ::mkdir(d.c_str(), 0755);
        const std::string probe = d + "/.probe";
        if (std::FILE *f = std::fopen(probe.c_str(), "w")) {
            std::fclose(f);
            std::remove(probe.c_str());
            return d;
        }
    }
    return {};
}

// Cache sizes (bounded_cache.hpp). On the TV's flash, or smaller in RAM: /tmp is a tmpfs, where
// app_dir_for falls back when the app's folder cannot be written (standing in for Media Player).
vplayer::CacheLimits thumbnail_limits(const std::string &dir) {
    vplayer::CacheLimits l;
    const bool ram = vplayer::on_tmpfs(dir);
    l.max_bytes = ram ? 16u << 20 : 48u << 20;
    l.max_entries = ram ? 64 : 400;
    l.max_file_bytes = 1u << 20;  // a BMP 320 wide: ~230 KB for 16:9, ~730 KB for a 9:16 phone video
    return l;
}

// The picture viewer's ready-made pictures (image_loader.hpp): a 1920×1080 JPEG is 0.3-1 MB.
vplayer::CacheLimits still_limits(const std::string &dir) {
    vplayer::CacheLimits l;
    const bool ram = vplayer::on_tmpfs(dir);
    l.max_bytes = ram ? 12u << 20 : 32u << 20;
    l.max_entries = ram ? 16 : 64;
    l.max_file_bytes = 3u << 20;
    return l;
}

// Where the theme's copy for the next start is kept (ui/palette.hpp: read_theme_cache).
std::string theme_cache_dir(const std::string &app_dir, const std::string &app_id) {
    return app_dir_for(app_dir, app_id, "prefs");
}

std::string read_file(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// The icons in the theme's accent and the text's colour: the app's SVGs with its orange and white
// replaced, in a folder of the app's own (written where they differ). The app's own folder for the
// default theme in white, or when that fails.
std::string themed_icon_dir(const std::string &app_dir, const std::string &app_id) {
    const std::string src = app_dir + "/icons";
    const vui::Palette &p = vui::palette();
    const vui::TextColour &text = vui::text_colour();
    const bool white = text.rgb == vui::kText;
    if (p.accent == vui::kIconAccent && white) return src;
    const std::string dst = app_dir_for(app_dir, app_id, std::string("icons/") + p.id + (white ? "" : std::string("-") + text.id));
    if (dst.empty()) return src;
    DIR *d = ::opendir(src.c_str());
    if (d == nullptr) return src;
    bool ok = true;
    int written = 0;
    while (const dirent *e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name.size() < 5 || name.compare(name.size() - 4, 4, ".svg") != 0) continue;
        const std::string svg = read_file(src + "/" + name);
        if (svg.empty()) {
            ok = false;
            break;
        }
        // The app's mark keeps its own orange (the brand, as on the launcher).
        std::string out = name == "logo-pylon.svg" ? svg : vui::recolor_svg(svg, p.accent, vui::accent_dim(p.accent));
        if (vui::icon_in_text_colour(name)) out = vui::recolor_svg_text(std::move(out), text.rgb);
        const std::string path = dst + "/" + name;
        if (read_file(path) == out) continue;
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!(f << out) || !f.flush()) {
            ok = false;
            break;
        }
        ++written;
    }
    ::closedir(d);
    if (!ok) {
        WNK_LOGW(kCat, "theme %s, text %s: icons not written to %s, the default ones show", p.id, text.id, dst.c_str());
        return src;
    }
    if (written > 0) WNK_LOGI(kCat, "theme %s, text %s: %d icons written to %s", p.id, text.id, written, dst.c_str());
    return dst;
}

// The interface's font this start, as main() read and checked its copy: for the log, Settings and a
// note when the one picked had to be left out.
struct StartFont {
    vplayer::FontChoice used;     // empty: Pylon Default (Inter)
    vplayer::FontChoice dropped;  // the one picked, left out: the last start with it died, or it cannot be used
    std::string dropped_name, why;
    bool trial = false;           // its trial copy was written: emptied once the first frames are drawn
};

// The font for this start (font_catalog.hpp): the copy's, unless the last start with it did not get
// through its first frames (its trial is still there) or the kit could not start with it (a font it
// cannot load stops its start). A left-out font's copy is emptied.
StartFont start_font(const std::string &app_dir, const std::string &prefs) {
    StartFont s;
    const vplayer::FontChoice c = vplayer::read_font_cache(prefs);
    const bool trial_left = !vplayer::read_font_trial(prefs).empty();
    if (vplayer::is_default_font(c)) {
        if (trial_left) vplayer::write_font_trial(prefs, {});
        return s;
    }
    if (trial_left || !vplayer::font_choice_usable(app_dir, c, &s.why)) {
        if (trial_left) s.why = "the last start with it did not get through";
        s.dropped = c;
        s.dropped_name = vplayer::font_choice_name(app_dir, c);
        vplayer::write_font_cache(prefs, {});
        vplayer::write_font_trial(prefs, {});
        return s;
    }
    s.used = c;
    s.trial = vplayer::write_font_trial(prefs, c);
    return s;
}

struct EngineResult {
    std::shared_ptr<vplayer::VlcEngine> engine;
    vplayer::VlcInfo info;
    vplayer::HwOptions hw;   // what the TV says it supports (Dolby Vision, Atmos)
    bool hw_available = false;
    std::string hw_why;
    std::vector<vplayer::HistoryEntry> history;  // read from the store on the same worker
    vplayer::AppSettings settings;
    std::vector<vplayer::MyPlaylist> my_playlists;
    vplayer::opensubs::Account subtitles_account;  // from the secret store
};

constexpr const char *kSecretsKey = "com.sostk.vplayer.secrets.v1";
constexpr const char *kSubtitlesAccount = "opensubtitles.account";

// The rail's items: Search, then the sections in Tab order, then Settings at the bottom.
constexpr int kRailSearch = 0;
constexpr int rail_index(Tab t) { return static_cast<int>(t) + 1; }

// The pages' side of the main screen. Left goes to the rail when nothing focusable lies to the left of
// the focused view on its row: the focus manager would otherwise slide diagonally to something on
// another row (from Home's Resume button down to a source card).
class PageStack : public View {
 public:
    std::function<void(Ui &)> to_rail;

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        if (e.action != input::Action::Left || e.phase == input::Phase::Release || !to_rail) return View::on_action(ui, e);
        View *f = ui.focused();
        if (f == nullptr || !ui.has_focus_within(this) || has_left_of(*this, f->screen_rect())) return View::on_action(ui, e);
        to_rail(ui);
        return true;
    }

 private:
    static bool has_left_of(View &v, const wnk::Rect &r) {
        for (const auto &c : v.children()) {
            if (!c->visible()) continue;
            if (c->focusable() && c->enabled()) {
                const wnk::Rect o = c->screen_rect();
                if (o.x + o.w <= r.x + 1 && o.y < r.y + r.h && o.y + o.h > r.y) return true;
            }
            if (has_left_of(*c, r)) return true;
        }
        return false;
    }
};

class MainScreen : public Screen {
 public:
    MainScreen(vplayer::Services &services, std::function<void(Ui &)> on_settings, std::function<void(Ui &)> on_search)
        : Screen("main"), s_(services), open_search_(std::move(on_search)), open_settings_(std::move(on_settings)) {
        add<vui::Backdrop>();  // the theme's accents under it all (Solid background off)
        auto &row = add<Row>(0);
        col_ = &row;
        row.set_width(Dim::fill());
        row.set_height(Dim::fill());

        // ---- the navigation rail ----
        std::vector<vui::NavRail::Item> items = {
            {"search", tr("Search"), "nav.search"},     {"home", tr("Home"), "nav.home"},
            {"videos", tr("Videos"), "nav.videos"},     {"music", tr("Music"), "nav.music"},
            {"browse", tr("Browse"), "nav.browse"},
            {"network", tr("Network"), "nav.network"},  {"playlists", tr("Playlists"), "nav.playlists"},
        };
        rail_ = &row.add<vui::NavRail>(
            std::move(items), vui::NavRail::Item{"settings", tr("Settings"), "nav.settings"},
            [this](Ui &ui, int i) {
                if (i == kRailSearch) {
                    open_search_(ui);
                } else if (i == rail_->count() - 1) {
                    open_settings_(ui);
                } else {
                    go(ui, static_cast<Tab>(i - 1));
                }
            },
            [this](Ui &ui) { pages_[static_cast<size_t>(current_)]->focus_main(ui); });

        // ---- pages, beside it ----
        auto &stack = row.add<PageStack>();
        stack.to_rail = [this](Ui &ui) { ui.focus(&rail_->item(rail_index(current_))); };
        stack_ = &stack;
        // Arrows stay in the page (Down past its last row never drops into the rail); Left at its left
        // edge goes to the rail (on_unhandled).
        stack.set_focus_scope(true, true);
        stack.set_width(Dim::fill());
        stack.set_height(Dim::fill());
        stack.set_padding(Insets{64, vui::metric::screen_y, vui::metric::screen_x, 0});
        pages_[static_cast<size_t>(Tab::Video)] = &stack.add<vplayer::HomePage>(s_);
        pages_[static_cast<size_t>(Tab::Videos)] = &stack.add<vplayer::VideosPage>(s_);
        pages_[static_cast<size_t>(Tab::Music)] = &stack.add<vplayer::MusicPage>(s_);
        browse_ = &stack.add<vplayer::BrowsePage>(s_);
        pages_[static_cast<size_t>(Tab::Browse)] = browse_;
        network_ = &stack.add<vplayer::NetworkPage>(s_, nullptr);
        pages_[static_cast<size_t>(Tab::Network)] = network_;
        playlists_ = &stack.add<vplayer::PlaylistsPage>(s_);
        pages_[static_cast<size_t>(Tab::Playlists)] = playlists_;
        for (size_t i = 0; i < pages_.size(); ++i) pages_[i]->set_visible(i == 0);
        for (auto *p : pages_) p->to_rail = [this](Ui &ui) { ui.focus(&rail_->item(rail_index(current_))); };
        rail_->set_current(rail_index(Tab::Video));

        // The clock, in a corner: above the top bar or below the page (Settings → Clock; off until
        // the settings say).
        clock_ = &add<vui::ScreenClock>();

        // Over everything: a black screen while a player another app started is on its way.
        cover_ = &add<vui::SplashCover>();
        cover_->set_visible(false);
    }

    vplayer::NetworkPage &network() { return *network_; }
    vui::NavRail &rail() { return *rail_; }
    // The music card left the rail while it had the focus: the section shown takes it.
    void now_playing_gone(Ui &ui) {
        if (ui.focused() == rail_->now_playing()) ui.focus(&rail_->item(rail_index(current_)));
    }

    // A {"play": ...} launch: a black screen instead of the home screen until the player opens (this is
    // the first screen, so it shows from the first frame, when the TV's splash goes). Back on it runs
    // `on_back`.
    void cover(Ui &ui, std::function<void(Ui &)> on_back) {
        col_->set_visible(false);  // its views unfocusable meanwhile
        cover_->on_back = std::move(on_back);
        cover_->set_visible(true);
        ui.focus(cover_);
    }
    bool covered() const { return cover_->visible(); }
    // The home screen back, for when the player is pushed right after (`player_next`: the focus goes
    // to the current page once this screen shows again) or at once (no player came).
    void uncover(Ui &ui, bool player_next) {
        if (!covered()) return;
        cover_->set_visible(false);
        cover_->on_back = nullptr;
        col_->set_visible(true);
        if (player_next) {
            refocus_ = true;
        } else {
            focus_page(ui);
        }
    }

    void on_show(Ui &ui) override {
        Screen::on_show(ui);
        if (refocus_) {
            refocus_ = false;
            focus_page(ui);
        }
    }

    // The settings arrived (after the pages were made): each page's remembered view.
    void apply_view_prefs(Ui &ui) {
        for (auto *p : pages_) p->apply_view_prefs(ui);
    }
    vplayer::PlaylistsPage &playlists() { return *playlists_; }
    // The clock's look, from the settings (read, or changed in Settings).
    void set_clock(const vplayer::AppSettings &s) { clock_->set_look(s.ui_clock); }

    // Shows a tab's page (and selects the tab) without moving focus.
    void show(Ui &ui, Tab tab) {
        const auto index = static_cast<size_t>(tab);
        if (index >= pages_.size()) return;
        rail_->set_current(rail_index(tab));
        for (size_t i = 0; i < pages_.size(); ++i) pages_[i]->set_visible(i == index);
        current_ = tab;
        pages_[index]->on_shown(ui);
    }

    // Focus inside the current page (its first focusable, or what it focused last). The rail's
    // current item is focused first for an instant: the rail is a focus scope that returns to the item
    // it last held, so Left from the page comes back to the section shown.
    void focus_page(Ui &ui) {
        ui.focus(&rail_->item(rail_index(current_)));
        pages_[static_cast<size_t>(current_)]->focus_main(ui, true);
    }

    // An action nothing took (the app's on_action): Left at the page's left edge moves to the rail's
    // current section.
    bool on_unhandled(Ui &ui, const input::ActionEvent &e) {
        if (e.action != input::Action::Left || !ui.has_focus_within(stack_)) return false;
        if (e.phase != input::Phase::Release) ui.focus(&rail_->item(rail_index(current_)));
        return true;
    }

    // Shows a tab and moves focus into its page.
    void go(Ui &ui, Tab tab) {
        show(ui, tab);
        focus_page(ui);
    }

    void browse_to(Ui &ui, const std::string &folder) {
        show(ui, Tab::Browse);
        ui.focus(&rail_->item(rail_index(Tab::Browse)));  // until the listing arrives and takes it
        browse_->open(ui, folder, {}, true);
    }

    bool on_action(Ui &ui, const input::ActionEvent &e) override {
        // Back that no page used: from another tab, return to Video first; from Video, "press Back
        // again to exit" (the shell's, done here so that its toast is in the app's language: main()
        // turns the shell's off).
        if (e.action == input::Action::Back && current_ != Tab::Video) {
            if (e.phase == input::Phase::Press) {
                show(ui, Tab::Video);
                ui.focus(&rail_->item(rail_index(Tab::Video)));
            }
            return true;
        }
        if (e.action == input::Action::Back) {
            if (e.phase != input::Phase::Press) return true;
            const uint32_t now = e.source.time_ms;
            if (last_back_ != 0 && now - last_back_ <= vui::kDoubleBackMs) {
                WNK_LOGI(kCat, "Back twice at root: quitting");
                s_.ctx->quit("double Back");
                return true;
            }
            last_back_ = now;
            WNK_LOGI(kCat, "Back at root: asking for a second Back");
            ui.toast(tr("Press Back again to exit"), vui::kDoubleBackMs);
            return true;
        }
        return Screen::on_action(ui, e);
    }

 private:
    vplayer::Services &s_;
    Row *col_ = nullptr;
    vui::SplashCover *cover_ = nullptr;
    vui::ScreenClock *clock_ = nullptr;
    bool refocus_ = false;
    vui::NavRail *rail_ = nullptr;
    View *stack_ = nullptr;
    std::array<vplayer::Page *, static_cast<size_t>(Tab::Count)> pages_{};
    vplayer::BrowsePage *browse_ = nullptr;
    vplayer::NetworkPage *network_ = nullptr;
    vplayer::PlaylistsPage *playlists_ = nullptr;
    std::function<void(Ui &)> open_search_;
    std::function<void(Ui &)> open_settings_;
    Tab current_ = Tab::Video;
    uint32_t last_back_ = 0;  // the first Back at the root (the second within vui::kDoubleBackMs quits)
};

class App : public wnk::app::Delegate {
 public:
    // `toast_place`: where toasts show in this run, as main() put them in the theme (toast_place.hpp);
    // `font`: the interface's font main() gave the kit.
    // `pip`: the window started as picture in picture (pip.hpp), for the launch's file.
    App(int toast_place, StartFont font, bool pip) : start_font_(std::move(font)), pip_(pip), pip_launch_(pip), floating_(pip) {
        services_.toast_place = toast_place;
        if (pip_) watch_pip();
        if (const char *type = SDL_GetHint("SDL_WEBOS_WINDOW_TYPE"); pip_ && type != nullptr) box_type_ = type;
    }

    bool on_action(wnk::app::Context &ctx, const input::ActionEvent &e) override {
        // The remote's play keys pause and resume the music in the background, from any screen.
        if (background_ && (e.action == input::Action::PlayPause || e.action == input::Action::Play ||
                             e.action == input::Action::Pause || e.action == input::Action::Stop)) {
            if (e.phase != input::Phase::Press) return true;
            if (e.action == input::Action::Stop) {
                background_->close(ctx.ui());
            } else if (e.action == input::Action::PlayPause || background_->paused() == (e.action == input::Action::Play)) {
                background_->toggle_pause(ctx.ui());
            }
            return true;
        }
        return main_ != nullptr && main_->on_unhandled(ctx.ui(), e);
    }

    void on_start(wnk::app::Context &ctx) override {
        // No debug lines in the TV's event log (the kit's line for every key was half of it), unless a
        // launch asks for them: {"debugLog": true} (apply_launch_params). The host keeps them.
        if constexpr (wnk::platform::kIsWebOS) {
            if (auto *log = wnk::log::default_logger()) log->set_level(wnk::log::Level::Info);
        }
        vui::set_icon_dir(themed_icon_dir(ctx.launch().app_dir, ctx.launch().app_id));
        auto &ui = ctx.ui();
        // Standing in for Media Player: Pylon's own settings, history and playlists (default_player.hpp).
        pylon_store_ = vplayer::open_pylon_store(ctx.launch().app_id);
        store_ = pylon_store_ ? pylon_store_.get() : ctx.store();
        if (pylon_store_) {
            WNK_LOGI(kCat, "key/value store: Pylon's own, under %s", ctx.launch().app_id.c_str());
        } else if (ctx.launch().app_id != vplayer::kPylonId) {
            WNK_LOGW(kCat, "key/value store: %s's own (Pylon's is not open to it)", ctx.launch().app_id.c_str());
        }
        // The UI language, before any text is made: the one picked in Settings (one blocking read of
        // the stored settings; the rest of them are read again on a worker below), else the TV's.
        const auto stored = vplayer::read_settings_checked(store_);
        vplayer::init_language(ctx.i18n().locale(), stored ? stored->ui_language : std::string());
        // The theme was set in main() from its copy in a file; the stored one wins from the next start
        // (a copy lost with /tmp, or never written). Not when the store could not be read.
        WNK_LOGI(kCat, "theme %s", vui::palette().id);
        WNK_LOGI(kCat, "core dumps: %s", core_dumps_on ? "on" : "off");  // main() set them; launch parameters may change it
        if (stored && vui::find_palette(stored->theme).id != std::string(vui::palette().id)) {
            const std::string id = vui::find_palette(stored->theme).id;
            const bool ok = vui::write_theme_cache(theme_cache_dir(ctx.launch().app_dir, ctx.launch().app_id), id);
            WNK_LOGI(kCat, "theme %s stored: %s for the next start", id.c_str(), ok ? "copied" : "not copied");
        }
        // The copies' folder (prefs_copy.hpp), found once: app_dir_for makes and probes it.
        prefs_dir_ = theme_cache_dir(ctx.launch().app_dir, ctx.launch().app_id);
        // The text's colour and the background: from their copies, as the theme; the stored ones win from
        // the next start.
        WNK_LOGI(kCat, "text colour %s, %s background", vui::text_colour().id, vui::glass_look() ? "accents" : "solid");
        if (stored && vui::find_text_colour(stored->text_colour).id != std::string(vui::text_colour().id)) {
            const bool ok = vui::write_text_colour_cache(prefs_dir_, vui::find_text_colour(stored->text_colour).id);
            WNK_LOGI(kCat, "text colour stored: %s for the next start", ok ? "copied" : "not copied");
        }
        if (stored && stored->solid_background == vui::glass_look()) {
            const bool ok = vui::write_solid_background_cache(prefs_dir_, stored->solid_background);
            WNK_LOGI(kCat, "background stored: %s for the next start", ok ? "copied" : "not copied");
        }
        // The accents' picture, on a worker; the screens' Backdrops show it once it is in.
        if (vui::glass_look()) {
            const vui::Palette *palette = &vui::palette();
            wnk::async::run_then_post<std::vector<uint8_t>>(
                ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
                [palette](const wnk::async::CancellationToken &) {
                    const auto t0 = std::chrono::steady_clock::now();
                    auto rgba = vui::render_backdrop(*palette);
                    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
                    WNK_LOGI(kCat, "backdrop %dx%d made in %lld ms", vui::kBackdropW, vui::kBackdropH,
                             static_cast<long long>(ms.count()));
                    return rgba;
                },
                [](std::vector<uint8_t> rgba) { vui::set_backdrop_picture(std::move(rgba), vui::kBackdropW, vui::kBackdropH); });
        }
        // The focus: from its copy too (the first frame); the stored one, when it differs, at once.
        WNK_LOGI(kCat, "focus colour %s, %d %% transparent", vui::focus_colour().id, vui::focus_transparency());
        if (stored) {
            const vui::FocusChoice want{vui::find_focus_colour(stored->focus_colour).id, stored->focus_transparency};
            if (want.id != vui::focus_colour().id || want.transparency != vui::focus_transparency()) {
                vui::set_focus(want.id, want.transparency);
                vui::apply_focus(ui);
                const bool ok = vui::write_focus_cache(prefs_dir_, want);
                WNK_LOGI(kCat, "focus colour %s, %d %% transparent stored: shown, %s", want.id.c_str(), want.transparency,
                         ok ? "copied" : "not copied");
            }
        }
        // The focus ring's move and the lists' scrolling, twice as quick as the kit's (KIT-GAP(focus-speed)):
        // the springs of views made later are set in on_frame.
        vplayer::compat::quicken_focus_ring(ui);
        // Toasts: their height came with the theme, their side is set here (toast_place.hpp). The stored
        // place wins from the next start, as the theme.
        WNK_LOGI(kCat, "toast place: %s", vplayer::toast_place_id(services_.toast_place));
        {
            const auto span = vplayer::toast_span_for(services_.toast_place, ui.canvas().w);
            ui.set_toast_span(span.left, span.right);
        }
        if (stored && stored->toast_place != services_.toast_place) {
            const bool ok = vplayer::write_toast_place_cache(prefs_dir_, stored->toast_place);
            WNK_LOGI(kCat, "toast place %s stored: %s for the next start", vplayer::toast_place_id(stored->toast_place),
                     ok ? "copied" : "not copied");
        }

        services_.ctx = &ctx;
        services_.store = store_;
        services_.history = &history_;
        if (const std::string d = app_dir_for(ctx, "tags"); !d.empty()) services_.tags_file = d + "/tags.json";
        services_.settings = &settings_;
        services_.ui_font_in_use = start_font_.used;
        // The player panel's subtitle fonts: all once found, Pylon's own until then (read here, a few files).
        services_.font_families = [this]() {
            if (font_families_) return *font_families_;
            scan_fonts();
            return vplayer::scan_font_families(services_.ctx->launch().app_dir, vplayer::catalog().locale().language, "");
        };
        services_.update_settings = [this](const std::function<void(vplayer::AppSettings &)> &change) {
            change(settings_);
            // Before the stored settings are read, saving would overwrite them with the defaults:
            // the change is applied to them once they arrive.
            if (!settings_loaded_) {
                early_changes_.push_back(change);
                return;
            }
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        };
        // The interface's font (main() gave it to the kit, font_catalog.hpp). One left out stays out:
        // dropped from the stored settings too, or their copy would bring it back at the next start.
        // Otherwise the stored one wins from the next start, as the theme.
        {
            const std::string app_dir = ctx.launch().app_dir;
            const std::string files = start_font_.used.empty() ? std::string() : " (" + vplayer::font_choice_text(start_font_.used) + ")";
            WNK_LOGI(kCat, "font %s%s", vplayer::font_choice_name(app_dir, start_font_.used).c_str(), files.c_str());
            if (!start_font_.dropped.empty())
                WNK_LOGW(kCat, "font %s left out: %s", start_font_.dropped_name.c_str(), start_font_.why.c_str());
            const vplayer::FontChoice want = stored ? vplayer::parse_font_choice(stored->ui_font) : vplayer::FontChoice{};
            if (stored && !start_font_.dropped.empty() && want == start_font_.dropped) {
                services_.update_settings([](vplayer::AppSettings &a) { a.ui_font.clear(); });
            } else if (stored && !(want == vplayer::read_font_cache(prefs_dir_))) {
                const bool ok = vplayer::write_font_cache(prefs_dir_, want);
                WNK_LOGI(kCat, "font stored: %s for the next start", ok ? "copied" : "not copied");
            }
            font_trial_since_ = std::chrono::steady_clock::now();
        }
        services_.store_bar_top = [this](float top) {
            if (std::lround(top) == std::lround(vplayer::read_bar_top_cache(prefs_dir_))) return;
            const bool ok = vplayer::write_bar_top_cache(prefs_dir_, top);
            WNK_LOGI(kCat, "control bar reaches %ld px: toasts above it from the next start (%s)", std::lround(top),
                     ok ? "copied" : "not copied");
        };
        services_.my_playlists = &my_playlists_;
        services_.set_subtitles_account = [this](const vplayer::opensubs::Account &a) {
            use_subtitles_account(a);
            auto *store = store_;
            if (store == nullptr) return;
            services_.ctx->pool().submit([store, a](const wnk::async::CancellationToken &) {
                wnk::storage::SecretStore secrets(*store, wnk::storage::luna_keymanager3(), kSecretsKey);
                const auto st = a.configured() ? secrets.put(kSubtitlesAccount, vplayer::opensubs::account_json(a))
                                               : secrets.remove(kSubtitlesAccount);
                WNK_LOGI(kCat, "subtitle-download account %s (%s): %s", a.configured() ? "saved" : "removed",
                         wnk::storage::protection_name(secrets.protection()), wnk::storage::secret_status_name(st));
            });
        };
        services_.save_my_playlists = [this] {
            auto *store = store_;
            if (store == nullptr) return;
            services_.ctx->pool().submit([store, json = vplayer::my_playlists_json(my_playlists_)](const wnk::async::CancellationToken &) {
                store->put("playlists.mine", json);
            });
        };
        services_.open_stream = [this, &ctx] {
            main_->go(ctx.ui(), Tab::Network);
            main_->network().open_url_dialog(ctx.ui());
        };
        services_.show_tab = [this, &ctx](Tab t) { main_->go(ctx.ui(), t); };
        services_.browse_to = [this, &ctx](const std::string &folder) { main_->browse_to(ctx.ui(), folder); };
        services_.play = [this, &ctx](const wnk::platform::FileEntry &e) { play(ctx.ui(), e); };
        // Music in the background: the player screen, kept here while the viewer browses.
        services_.player_to_background = [this](Ui &u) {
            std::unique_ptr<Screen> s = nav_->take_top(u);
            if (dynamic_cast<vplayer::PlayerScreen *>(s.get()) == nullptr) {
                if (s) nav_->push(u, std::move(s));
                return;
            }
            background_.reset(static_cast<vplayer::PlayerScreen *>(s.release()));
            show_now_playing(u);
        };
        services_.enter_pip = [this](Ui &u) { enter_pip(u); };
        services_.background_closed = [this](Ui &u) {
            // Called from the screen's own update: retired, destroyed after the frame.
            if (background_) u.retire(std::move(background_));
            show_now_playing(u);
        };
        services_.has_queue = [this] { return background_ != nullptr; };
        services_.enqueue = [this](Ui &u, const wnk::platform::FileEntry &e, bool next) {
            if (!background_) return;
            if (next) {
                background_->queue().insert_next(e);
            } else {
                background_->queue().append(e);
            }
            background_->queue_changed();
            u.toast(next ? tr("Plays next") : tr("Added to the queue"));
        };
        services_.play_queue = [this, &ctx](std::vector<wnk::platform::FileEntry> queue, size_t index, bool shuffle) {
            open_player(ctx.ui(), std::move(queue), index, vplayer::PlayOrigin::Ui, shuffle);
        };
        services_.view_images = [this, &ctx](std::vector<wnk::platform::FileEntry> queue, size_t index) {
            open_viewer(ctx.ui(), std::move(queue), index);
        };

        nav_ = &ui.root().add<Navigator>();
        // The music card in the rail: back into the player.
        auto open_background = [this](Ui &u) {
            if (!background_ || nav_->top() != main_) return;
            nav_->push(u, std::move(background_));
            show_now_playing(u);
        };
        auto main = std::make_unique<MainScreen>(
            services_, [this](Ui &u) { show_settings(u); },
            [this](Ui &u) { nav_->push(u, std::make_unique<vplayer::SearchScreen>(services_)); });
        main_ = main.get();
        main_->rail().on_open_now_playing = open_background;
        main_->rail().on_logo_click = [this](Ui &u) { show_version(u); };
        nav_->push(ui, std::move(main));
        main_->focus_page(ui);  // start in the page (Resume, or the first source), not in the rail
        apply_launch_params(ctx, ctx.launch().params_json);
        if (!start_font_.dropped.empty())
            ui.toast(tr("The font {name} could not be used: back to Pylon Default.", {{"name", start_font_.dropped_name}}));

        const std::string app_dir = ctx.launch().app_dir;
        auto *store = store_;
        wnk::async::run_then_post<EngineResult>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
            [app_dir, store](const wnk::async::CancellationToken &) {
                EngineResult r;
                r.history = vplayer::read_history(store);  // blocking store reads: here, on a worker
                if (store != nullptr) {
                    wnk::storage::Entry e;
                    if (store->get("playlists.mine", &e) == wnk::storage::Status::Ok)
                        r.my_playlists = vplayer::my_playlists_from_json(e.value);
                }
                r.settings = vplayer::read_settings(store);
                if (store != nullptr) {  // the subtitle-download account, sealed where the TV can
                    wnk::storage::SecretStore secrets(*store, wnk::storage::luna_keymanager3(), kSecretsKey);
                    std::string text;
                    if (secrets.get(kSubtitlesAccount, &text) == wnk::storage::SecretStatus::Ok)
                        r.subtitles_account = vplayer::opensubs::account_from_json(text);
                }
                r.engine = vplayer::VlcEngine::create(app_dir, r.info, store);
                // The TV's decoders and what it may be told about (blocking Luna calls: here, on a worker).
                r.hw_available = vplayer::hw_playback_available(&r.hw_why);
                if (r.hw_available) {
                    const auto caps = wnk::media::DeviceMediaCaps::detect();
                    r.hw.dolby_vision = caps.dolby_vision == true;
                    r.hw.atmos = caps.dolby_atmos == true;
                }
                return r;
            },
            [this, &ctx](EngineResult r) {
                engine_ = std::move(r.engine);
                vlc_info_ = std::move(r.info);
                history_.adopt(store_, std::move(r.history));
                my_playlists_ = std::move(r.my_playlists);
                use_subtitles_account(r.subtitles_account);
                settings_ = r.settings;
                settings_loaded_ = true;
                if (!early_changes_.empty()) {
                    for (const auto &c : early_changes_) c(settings_);
                    early_changes_.clear();
                    vplayer::save_settings(store_, settings_, ctx.pool());
                }
                check_tv_player();
                if (settings_.survival_mode) run_survival_script(ctx, true);  // its mount went with a TV restart
                main_->apply_view_prefs(ctx.ui());
                main_->set_clock(settings_);
                history_.set_resume(settings_.resume);
                if (settings_.software_only && decoder_ == "auto") decoder_ = "software";
                hw_ = r.hw;
                hw_available_ = r.hw_available;
                if (engine_) {
                    // libVLC's sign-in and certificate questions, and the network page's discovery.
                    dialogs_ = std::make_unique<vplayer::VlcDialogs>(engine_->instance(), ctx.dispatcher(),
                                                                     [&ctx]() -> Ui & { return ctx.ui(); });
                    dialogs_->on_login_cancelled = [this] { services_.login_cancelled = std::chrono::steady_clock::now(); };
                    if (engine_->remembers_signins() && !engine_->signins_encrypted())
                        dialogs_->remember_label = tr("Remember on this TV (this TV stores it unencrypted)");
                    main_->network().set_vlc(engine_->instance());
                    const std::string thumbs = thumbnail_dir(ctx);
                    thumbnails_ = std::make_unique<vplayer::Thumbnails>(engine_->instance(), thumbs,
                                                                        thumbnail_limits(thumbs), ctx.dispatcher());
                    services_.thumbnails = thumbnails_.get();
                    services_.vlc = engine_->instance();
                    if (images_) images_->set_vlc(engine_->instance());
                }
                WNK_LOGI(kCat, "hardware decoding: %s%s (Dolby Vision %s, Atmos %s)", r.hw_available ? "yes" : "no",
                         r.hw_available ? "" : (", " + r.hw_why).c_str(), r.hw.dolby_vision ? "yes" : "no",
                         r.hw.atmos ? "yes" : "no");
                if (pending_play_) {  // a {"play": ...} launch waited for the engine
                    auto l = std::move(*pending_play_);
                    pending_play_.reset();
                    play_launch(ctx.ui(), std::move(l));
                }
                if (main_->covered()) {  // no player came after all: the home screen, with play()'s toast
                    main_->uncover(ctx.ui(), false);
                    WNK_LOGI(kCat, "launch cover lifted: no player");
                }
            });
        WNK_LOGI(kCat, "started");
    }

    // Home, or another app in front: the playing video or music pauses (webOS would let it play on,
    // unseen). It stays paused on return.
    void on_lifecycle(wnk::app::Context &, const wnk::app::Lifecycle::Transition &t) override {
        if (window_switch_) {  // pip_window's own hide and show: no pause
            if (t.to != wnk::app::State::Suspended) window_switch_ = false;
            return;
        }
        if (t.to != wnk::app::State::Suspended) return;
        if (nav_ != nullptr)
            if (auto *p = dynamic_cast<vplayer::PlayerScreen *>(nav_->top())) p->pause_for_background();
        if (background_) background_->pause_for_background();
    }

    void on_relaunch(wnk::app::Context &ctx, const std::string &params_json) override {
        apply_launch_params(ctx, params_json);
    }

    // Settings → "Open Pylon instead of the TV's Media Player" (default_player.hpp), at start: the
    // script's last output (from the switch, or from the TV's start).
    void check_tv_player() {
        if constexpr (!wnk::platform::kIsWebOS) return;
        const std::string log = read_file(vplayer::kDefaultPlayerLog);
        if (!log.empty()) WNK_LOGI(kCat, "default-player.sh, last run:\n%s", log.c_str());
    }

    // Runs the script as root in the background, the settings stored first: when SAM restarts, it
    // closes Pylon (the toast says so). Still running after the script ended (it did not
    // restart SAM): its error, if any, as a toast.
    void run_tv_player_script(wnk::app::Context &ctx, bool on) {
        const std::string command = vplayer::default_player_command(ctx.launch().app_dir, on);
        if (command.empty()) {
            WNK_LOGW(kCat, "TV player: not run, a quote in the app's folder %s", ctx.launch().app_dir.c_str());
            return;
        }
        const bool restarts = on != vplayer::tv_player_replaced(read_file("/proc/1/mounts"));
        if (restarts) {
            ctx.ui().toast(on ? tr("Pylon closes and then opens instead of the TV's Media Player")
                              : tr("Pylon closes and the TV's Media Player is back"),
                           6000);
        }
        WNK_LOGI(kCat, "TV player: running %s", command.c_str());
        wnk::async::run_then_post<std::string>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
            [store = store_, s = settings_, command](const wnk::async::CancellationToken &cancel) {
                vplayer::store_settings(store, s);
                const vplayer::ExecResult r = vplayer::root_exec(command);
                if (!r.ok) return "error: " + (r.err.empty() ? r.why : r.err);
                for (int i = 0; i < 90 && !cancel.cancelled(); ++i) {  // up to 45 s: SAM takes up to 30
                    const std::string log = read_file(vplayer::kDefaultPlayerLog);
                    if (log.find("on:") != std::string::npos || log.find("off:") != std::string::npos ||
                        log.find("error:") != std::string::npos)
                        return log;
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                return std::string();
            },
            [&ctx](std::string log) {
                WNK_LOGI(kCat, "TV player: script output:\n%s", log.c_str());
                const size_t e = log.find("error:");
                if (e == std::string::npos) return;
                const std::string reason = log.substr(e + 7, log.find('\n', e) - e - 7);
                ctx.ui().toast(tr("Could not replace the TV's player: {reason}", {{"reason", reason}}), 8000);
            });
    }

    // Settings → Survival mode (pip.hpp): the script as root with on (and the IDs) or off; its error as a toast.
    void run_survival_script(wnk::app::Context &ctx, bool on) {
        if constexpr (!wnk::platform::kIsWebOS) return;
        std::vector<std::string> ids;
        if (on) {
            ids.emplace_back(vplayer::kPylonId);
            if (settings_.replace_tv_player) ids.emplace_back(vplayer::kTvPlayerId);  // Pylon runs as Media Player too
        }
        const std::string command = vplayer::pip::survival_command(ctx.launch().app_dir, ids);
        if (command.empty()) {
            WNK_LOGW(kCat, "survival mode: not run, a quote in the app's folder %s", ctx.launch().app_dir.c_str());
            return;
        }
        WNK_LOGI(kCat, "survival mode: running %s", command.c_str());
        wnk::async::run_then_post<vplayer::ExecResult>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
            [command](const wnk::async::CancellationToken &) { return vplayer::root_exec(command); },
            [&ctx](vplayer::ExecResult r) {
                const std::string why = r.err.empty() ? r.why : r.err;
                WNK_LOGI(kCat, "survival mode: %s%s", r.ok ? "done" : "failed: ", r.ok ? "" : why.c_str());
                if (!r.ok) ctx.ui().toast(tr("Survival mode did not switch: {reason}", {{"reason", why}}), 8000);
            });
    }

    // KIT-GAP(late-release): drops the repeat SDL-webOS adds when a key-up comes late (one press moved
    // two places), and a held key's repeats past one a frame (kit_compat/key_filter.hpp). The kit's key
    // mapper still pairs the release with the press.
    // The time from a press to its frame on screen is logged (on_frame), and per key-up the repeats
    // dropped since: many with the key-up mean the TV handed it over late.
    bool on_key(wnk::app::Context &ctx, const wnk::input::KeyEvent &e) override {
        if (in_pip_box()) {  // a key reached the box: not Pylon's, the remote goes back to the app below
            if (e.down) give_focus_back("key");
            return true;
        }
        using Verdict = vplayer::compat::RepeatFilter::Verdict;
        const bool repeat = e.down && e.repeat;
        const Verdict v = key_filter_.check(e, repeat && vplayer::compat::release_queued(e.scancode));
        if (v == Verdict::Released) ++dropped_released_;
        if (v == Verdict::Frame) ++dropped_frame_;
        if (v != Verdict::Take) return true;
        if (!e.down && dropped_released_ + dropped_frame_ > 0) {
            WNK_LOGD("key", "up sc=%d: dropped %d repeats that came with it, %d past one a frame", e.scancode,
                     dropped_released_, dropped_frame_);
            dropped_released_ = dropped_frame_ = 0;
        }
        if (e.down) last_input_ = std::chrono::steady_clock::now();
        if (e.down && !e.repeat) {
            press_at_ = last_input_;
            press_frames_ = 0;
        }
        return wnk::app::Delegate::on_key(ctx, e);
    }

    // The pointer (Magic Remote, mouse) and game controllers count as input for pace_frame, like keys.
    // The kit handles them as before. The left button also goes to the rail's mark, which the kit does not
    // click (not focusable), while the main screen is on top with no dialog over it.
    bool on_pointer(wnk::app::Context &ctx, const wnk::input::PointerEvent &e) override {
        using T = wnk::input::PointerEvent::Type;
        if (e.type == T::Move || e.type == T::Press || e.type == T::Release || e.type == T::Wheel)
            last_input_ = std::chrono::steady_clock::now();
        // Picture in picture: the box's close button and the click that brings the whole screen. The
        // window takes the pointer only in the box on the TV.
        if (auto *p = pip_player(); p != nullptr && p->pip()) {
            p->pip_pointer(ctx.ui(), e, ctx.ui().renderer().mapping().to_logical({e.x, e.y}));
            return true;
        }
        if ((e.type == T::Press || e.type == T::Release) && e.button == 1 && main_ != nullptr && nav_ != nullptr &&
            nav_->top() == main_ && ctx.ui().top_dialog() == nullptr) {
            main_->rail().logo_pointer(ctx.ui(), e.type == T::Press,
                                       ctx.ui().renderer().mapping().to_logical({e.x, e.y}));
        }
        return false;
    }
    bool on_gamepad(wnk::app::Context &ctx, const wnk::input::GamepadEvent &e) override {
        last_input_ = std::chrono::steady_clock::now();
        return wnk::app::Delegate::on_gamepad(ctx, e);
    }

    // Picture in picture from the player's control bar (pip.hpp): the card becomes a floating window
    // (pip_window) over the app the TV shows once the card is gone. Leaving the player then quits, as
    // after a "pip" launch.
    void enter_pip(Ui &ui) {
        auto *p = nav_ != nullptr ? dynamic_cast<vplayer::PlayerScreen *>(nav_->top()) : nullptr;
        if (p == nullptr || p->pip_enabled()) return;
        WNK_LOGI(kCat, "picture in picture: from the player");
        if (!pip_) watch_pip();
        pip_ = true;
        p->set_on_leave([this](Ui &, std::function<void()> release, const std::string &notice) {
            quit_after_player(std::move(release), notice);
        });
        SDL_SetHint("SDL_VIDEO_EGL_ALLOW_TRANSPARENCY", "1");  // no opaque region from now on
        p->start_pip(ui, [this](bool in_box, const wnk::Rect &box) { return pip_window(in_box, box); });
    }

    // The player's box and its whole screen (PlayerScreen::set_pip): in the box a floating window with
    // the box's input region and no focus; on the whole screen a card again, the app in front, which the
    // TV gives the sound back to (the app below may have taken it). A new type means a new surface (the
    // fork's hide and show: the compositor's card view disables the item it lets go of), without the
    // pause hiding brings; true then, for the player to open the TV's picture again on it.
    bool pip_window(bool in_box, const wnk::Rect &box) {
        set_pip_window(in_box, box);
        if (in_box == floating_) return false;
        floating_ = in_box;
        SDL_SetHint("SDL_WEBOS_WINDOW_TYPE", in_box ? box_type_.c_str() : "_WEBOS_WINDOW_TYPE_CARD");
        SDL_Window *w = SDL_GL_GetCurrentWindow();
        if (w == nullptr) return false;
        window_switch_ = true;
        SDL_HideWindow(w);
        SDL_ShowWindow(w);
        return true;
    }

    // Picture in picture (pip.hpp): the player on top when it plays in the box or came from one.
    vplayer::PlayerScreen *pip_player() const {
        if (!pip_ || nav_ == nullptr) return nullptr;
        auto *p = dynamic_cast<vplayer::PlayerScreen *>(nav_->top());
        return p != nullptr && p->pip_enabled() ? p : nullptr;
    }
    // The window is the box (the player in it, or not open yet).
    bool in_pip_box() const { return floating_; }
    // The compositor gives a new window the remote though it asked for no focus (webocu-shades saw it
    // on the webOS Hub): needFocus again, true then false, hands it back. At most once a second.
    void give_focus_back(const char *why) {
        const auto now = std::chrono::steady_clock::now();
        if (now - refocus_at_ < std::chrono::seconds(1)) return;
        refocus_at_ = now;
        WNK_LOGI(kCat, "picture in picture: the remote back to the app below (%s)", why);
        SDL_SetHint("SDL_WEBOS_SURFACE_PROPS", "needFocus=true");
        SDL_SetHint("SDL_WEBOS_SURFACE_PROPS", "needFocus=false");
    }

    // Every frame is presented (main(): redraw_on_change), but at rest only every second one at 60 Hz,
    // to spare the CPU: frames at least kRestFrame apart. Every frame for a second after input (the
    // focus ring and the lists move) and on the player's screen (video). Input ends the wait at once.
    // (Not while the kit counts the pointer as shown: after any use of it that could last the whole run.)
    // Once a minute the log says how the frames went.
    static constexpr std::chrono::milliseconds kRestFrame{30}, kQuickAfterInput{1000};
    void pace_frame(wnk::app::Context &) {
        using clock = std::chrono::steady_clock;
        const auto now = clock::now();
        const bool player = nav_ != nullptr && dynamic_cast<vplayer::PlayerScreen *>(nav_->top()) != nullptr;
        const bool after_input = now - last_input_ < kQuickAfterInput;
        ++(player ? frames_player_ : after_input ? frames_input_ : frames_rest_);
        if (!player && !after_input && now - last_frame_ < kRestFrame) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(last_frame_ + kRestFrame - now);
            SDL_WaitEventTimeout(nullptr, static_cast<int>(left.count()) + 1);  // leaves the event queued
        }
        last_frame_ = clock::now();
        if (frames_since_ == clock::time_point{}) frames_since_ = now;
        if (now - frames_since_ >= std::chrono::minutes(1)) log_frames();
    }
    void log_frames() {
        if (frames_rest_ + frames_input_ + frames_player_ == 0) return;
        WNK_LOGI(kCat, "frames in the last minute: %d at rest, %d after input, %d in the player", frames_rest_,
                 frames_input_, frames_player_);
        frames_rest_ = frames_input_ = frames_player_ = 0;
        frames_since_ = std::chrono::steady_clock::now();
    }

    void on_frame(wnk::app::Context &ctx, float dt) override {
        pace_frame(ctx);
        if (pip_focus_gained.exchange(false)) {
            WNK_LOGI(kCat, "picture in picture: window focus gained%s", in_pip_box() ? " in the box" : "");
            if (in_pip_box()) give_focus_back("focus");
        }
        if (const int media = pip_media.exchange(0); media != 0)
            if (auto *p = pip_player(); p != nullptr && p->pip())
                p->pip_media_change(media > 0, media == 2 || media == -2);
        if (quit_at_ && std::chrono::steady_clock::now() >= *quit_at_) {  // reset_everything
            quit_at_.reset();
            WNK_LOGI(kCat, "reset: quitting");
            ctx.quit("reset");
            return;
        }
        // The font's trial: this start got through its first frames with it (font_catalog.hpp).
        if (start_font_.trial && std::chrono::steady_clock::now() - font_trial_since_ >= std::chrono::seconds(10)) {
            start_font_.trial = false;
            const bool ok = vplayer::write_font_trial(prefs_dir_, {});
            WNK_LOGI(kCat, "font trial over: %s", ok ? "the font stays" : "trial copy not emptied");
        }
        key_filter_.new_frame();
        // The press came before this iteration's frame hook; by the next one its frame was swapped.
        if (press_frames_ >= 0 && ++press_frames_ == 2) {
            press_frames_ = -1;
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - press_at_);
            WNK_LOGD("key", "on screen after %lld ms", static_cast<long long>(ms.count()));
        }
        // KIT-GAP(focus-speed): the scrolling of views made since, a dialog's list at once (a few views),
        // the screens' once a second.
        if (wnk::ui::Dialog *d = ctx.ui().top_dialog()) vplayer::compat::quicken_scrolling(*d);
        if ((quicken_s_ += dt) >= 1) {
            quicken_s_ = 0;
            vplayer::compat::quicken_scrolling(ctx.ui().root());
        }
        // Settings → "Share USB drives with root": drives the TV did not share, on any screen.
        root_usb_.poll(ctx, settings_loaded_ && settings_.root_usb_share, dt);
        if (background_) {
            background_->update(ctx.ui(), dt);  // may stop it (background_closed)
            show_now_playing(ctx.ui());
        }
    }

    // Settings → Focus colour / Focus transparency: stored, shown at once, copied for the next start.
    // Settings → Font: the families, found on a worker the first time (the TV's take a few seconds).
    // Picking one stores it for the next start and names it on the Settings row.
    void show_fonts(Ui &ui, wnk::ui::ValueRow &row) {
        const std::string app_dir = services_.ctx->launch().app_dir;
        const vplayer::FontChoice chosen = vplayer::parse_font_choice(settings_.ui_font);
        const std::string current = vplayer::font_file(app_dir, chosen.empty() ? vplayer::kDefaultFontRegular : chosen.regular);
        auto screen = std::make_unique<vui::FontScreen>(current, app_dir + "/fonts", [this, &row, app_dir](Ui &u, const vplayer::FontFamily &f) {
            const vplayer::FontChoice c = vplayer::font_choice_for(f, app_dir);
            if (vplayer::font_choice_text(c) == settings_.ui_font) return;
            settings_.ui_font = vplayer::font_choice_text(c);
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
            const bool copied = vplayer::write_font_cache(prefs_dir_, c);
            WNK_LOGI(kCat, "font %s: %s | %s (%s)", f.name.c_str(), f.regular.c_str(), f.bold.c_str(),
                     copied ? "copied for the next start" : "copy not written");
            row.set_value(f.name);
            if (u.toast_visible()) return;
            u.toast(c == start_font_.used ? tr("Pylon shows this now.") : tr("The change shows the next time Pylon starts."));
        });
        auto *fonts = screen.get();
        nav_->push(ui, std::move(screen));
        if (font_families_) {
            fonts->set_families(ui, *font_families_);
            return;
        }
        scan_fonts();
    }

    // The font families, Pylon's and the TV's, on a worker once (the TV's take a few seconds); an open
    // Font screen gets them as they come.
    void scan_fonts() {
        if (font_families_ || font_scan_running_) return;
        font_scan_running_ = true;
        const std::string app_dir = services_.ctx->launch().app_dir;
        const std::string language = vplayer::catalog().locale().language;
        auto &ctx = *services_.ctx;
        wnk::async::run_then_post<std::vector<vplayer::FontFamily>>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
            [app_dir, language](const wnk::async::CancellationToken &) {
                const auto t0 = std::chrono::steady_clock::now();
                auto families = vplayer::scan_font_families(app_dir, language);
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
                size_t tv = 0;
                for (const auto &f : families) tv += f.system ? 1 : 0;
                WNK_LOGI(kCat, "fonts: %zu families for %s (%zu the TV's) in %lld ms", families.size(), language.c_str(), tv,
                         static_cast<long long>(ms.count()));
                return families;
            },
            [this](std::vector<vplayer::FontFamily> families) {
                font_scan_running_ = false;
                font_families_ = std::move(families);
                if (auto *open = dynamic_cast<vui::FontScreen *>(nav_->top())) open->set_families(services_.ctx->ui(), *font_families_);
            });
    }

    void set_focus(Ui &ui) {
        const vui::FocusChoice f{vui::find_focus_colour(settings_.focus_colour).id, settings_.focus_transparency};
        vplayer::save_settings(store_, settings_, services_.ctx->pool());
        vui::set_focus(f.id, f.transparency);
        vui::apply_focus(ui);
        const bool copied = vui::write_focus_cache(prefs_dir_, f);
        WNK_LOGI(kCat, "focus colour set to %s, %d %% transparent (%s)", f.id.c_str(), f.transparency,
                 copied ? "copied for the next start" : "copy not written");
    }

    // The rail's music card, from the player kept in the background (or gone).
    void show_now_playing(Ui &ui) {
        if (main_ == nullptr) return;
        if (!background_) {
            main_->rail().set_now_playing("", "", false);
            main_->now_playing_gone(ui);
            return;
        }
        main_->rail().set_now_playing(vplayer::display_name(background_->current().name),
                                      background_->now_playing_detail(), background_->paused());
    }

    void on_stop(wnk::app::Context &) override {
        log_frames();
        cancel_.cancel();
        background_.reset();  // music in the background: its libVLC player before the engine
        services_.thumbnails = nullptr;
        services_.vlc = nullptr;
        thumbnails_.reset();  // its thread uses libVLC: before the engine
        if (images_) images_->shutdown();  // so does the picture loader's (a viewer may still hold it)
        dialogs_.reset();
        engine_.reset();
    }

 private:
    // A player for one file: on the TV the hardware path (libVLC demuxes, the TV decodes) for video
    // unless `software` or the "decoder" launch parameter says otherwise; libVLC's own decoders for
    // the rest; the demo engine in host builds without libVLC.
    std::unique_ptr<vplayer::Playback> open_playback(const wnk::platform::FileEntry &e, bool software,
                                                     const vplayer::AudioEffects &effects = {}) {
        const bool audio_only = e.kind == wnk::platform::FileKind::Audio;
        // Disc images: with menus (Settings), on the software path, which draws the menu's buttons
        // and takes the remote's arrows and OK for them; without, they start at the main film (the
        // panel's Titles list reaches the extras).
        auto base = vlc_options_;
        const bool disc = vplayer::is_disc(e);
        if (disc && !settings_.disc_menus) {
            base.push_back(":no-bluray-menu");
            base.push_back(":no-dvdnav-menu");
        }
        const bool hw = engine_ && hw_available_ && !software && !audio_only && decoder_ != "software" &&
                        !(disc && settings_.disc_menus);
        // Settings: languages. VLC picks the subtitle track ("any": the first one) on both paths,
        // and the audio track on the software path; the TV decoder path is told below.
        if (!settings_.subtitle_language.empty()) base.push_back(":sub-language=" + settings_.subtitle_language);
        if (!settings_.audio_language.empty()) base.push_back(":audio-language=" + settings_.audio_language);
        // Text subtitles that are not UTF-8: VLC's subsdec reads them in this encoding on the software
        // path, VlcSource on the TV decoder path (it reads the option back).
        base.push_back(":subsdec-encoding=" + vplayer::resolve_subtitle_encoding(settings_.subtitle_encoding,
                                                                                 settings_.subtitle_language,
                                                                                 vplayer::catalog().locale().language));
        if (hw) {
            WNK_LOGI(kCat, "engine: hardware (TV decoder) for %s", e.name.c_str());
            auto hw = hw_;
            hw.force_pcm = settings_.audio_pcm;
            if (!settings_.audio_language.empty())
                hw.prefer_audio = [code = settings_.audio_language](const std::string &lang) {
                    return vplayer::language_matches(lang, code);
                };
            return vplayer::open_hw_playback(engine_->instance(), e.path, services_.ctx->dispatcher(), hw, base, effects);
        }
        if (engine_) {
            WNK_LOGI(kCat, "engine: software (libVLC) for %s", e.name.c_str());
            // The subtitles' look is the player's, not this file's (VLC's text renderer does not see
            // a media's options): the player screen sets it on the playback (set_subtitle_look). Their
            // font (Settings → Subtitles) goes on the player before play.
            const std::string app_dir = services_.ctx->launch().app_dir;
            const auto font = vplayer::subtitle_font_for(settings_.subtitle_font, start_font_.used, app_dir);
            return vplayer::open_vlc_playback(engine_->instance(), e.path, base, effects, font.text);
        }
        if (vlc_info_ && !vlc_info_->available) return vplayer::open_demo_playback();
        return nullptr;
    }

    // Opens the player on `e`, with the playable files of its folder as the queue (previous/next,
    // play the next file automatically).
    void play(Ui &ui, const wnk::platform::FileEntry &e, vplayer::PlayOrigin origin = vplayer::PlayOrigin::Ui) {
        WNK_LOGI(kCat, "play: %s", vplayer::loggable(e.path).c_str());
        if (!engine_ && !vlc_info_) {
            ui.toast(tr("The player is still starting. Try again in a moment."));
            return;
        }
        std::vector<wnk::platform::FileEntry> queue;
        size_t index = 0;
        std::vector<wnk::platform::FileEntry> entries;
        std::string err;
        const std::string folder = e.path.substr(0, e.path.rfind('/'));
        if (wnk::platform::list_folder(folder, &entries, &err, 5000)) {
            for (auto &x : entries) {
                const bool disc = vplayer::is_disc(x);
                if (x.kind != wnk::platform::FileKind::Video && x.kind != wnk::platform::FileKind::Audio && !disc) continue;
                if (x.path == e.path) index = queue.size();
                queue.push_back(std::move(x));
            }
        }
        if (queue.empty() || queue[index].path != e.path) {
            queue.assign(1, e);
            index = 0;
        }
        open_player(ui, std::move(queue), index, origin);
    }

    // What a {"play": ...} launch opens: the file, or the caller's list with the file at `index`.
    struct LaunchPlay {
        std::vector<wnk::platform::FileEntry> queue;  // never empty
        size_t index = 0;
        std::string group;  // the list's name ("group"), under the title
        bool pictures = false;  // pictures (the system player's payload): the picture viewer, not the player
    };

    // A {"play": ...} launch: the caller's list as the queue (its "group" under the title), else the
    // file with its folder, as play() does.
    void play_launch(Ui &ui, LaunchPlay l) {
        if (l.pictures) {
            WNK_LOGI(kCat, "view: %s (%zu of %zu)", vplayer::loggable(l.queue[l.index].path).c_str(), l.index + 1,
                     l.queue.size());
            open_viewer(ui, std::move(l.queue), l.index, vplayer::PlayOrigin::Launch);
            return;
        }
        if (l.queue.size() < 2) {
            play(ui, l.queue.front(), vplayer::PlayOrigin::Launch);
            return;
        }
        WNK_LOGI(kCat, "play: %s (%zu of a list of %zu)", vplayer::loggable(l.queue[l.index].path).c_str(), l.index + 1,
                 l.queue.size());
        open_player(ui, std::move(l.queue), l.index, vplayer::PlayOrigin::Launch, false, l.group);
    }

    // A launch that plays something ("play", "payload"). Another app started it (Lampa's plugin, the
    // TV's own callers): leaving the player quits Pylon, back to that app, unless {"onClose":
    // "back"} asks to stay in Pylon (tests, callers that want that). Before the engine is up, a
    // black screen instead of the home screen; Back on it: back to the app that started Pylon (or,
    // with "onClose": "back", to the home screen), without the file.
    void start_launch(wnk::app::Context &ctx, const nlohmann::json &j, LaunchPlay l) {
        launch_exit_ = true;
        if (auto oc = j.find("onClose"); oc != j.end() && oc->is_string()) launch_exit_ = oc->get<std::string>() != "back";
        if (pip_) launch_exit_ = true;  // the picture-in-picture window suits the player only
        if (vlc_info_) {
            play_launch(ctx.ui(), std::move(l));  // the engine is up (a relaunch)
            return;
        }
        pending_play_ = std::move(l);  // played when the engine reports
        main_->cover(ctx.ui(), [this, &ctx](Ui &ui) {
            pending_play_.reset();
            if (launch_exit_) {
                WNK_LOGI(kCat, "Back before the player opened: quitting");
                ctx.quit("Back before the player opened");
            } else {
                main_->uncover(ui, false);
            }
        });
    }

    void open_player(Ui &ui, std::vector<wnk::platform::FileEntry> queue, size_t index,
                     vplayer::PlayOrigin origin = vplayer::PlayOrigin::Ui, bool shuffle = false,
                     const std::string &group = {}) {
        if (queue.empty()) return;
        if (!engine_ && !vlc_info_) {
            ui.toast(tr("The player is still starting. Try again in a moment."));
            return;
        }
        // A player already open (a relaunch with "play", or a file opened from elsewhere) is replaced:
        // closed as a plain player, so one another app started does not quit the app on its way out.
        if (background_) background_->close(ui);  // the music stops for the new file
        if (auto *open_player = dynamic_cast<vplayer::PlayerScreen *>(nav_->top())) {
            open_player->set_on_leave(nullptr);
            open_player->close(ui);
        }
        auto player = std::make_unique<vplayer::PlayerScreen>(
            services_, *nav_, [this](const wnk::platform::FileEntry &f, bool sw, const vplayer::AudioEffects &fx) {
                return open_playback(f, sw, fx);
            }, std::move(queue),
            index);
        if (shuffle) player->shuffle_queue();
        // Started by another app ({"play": ...}): leaving the player quits, and webOS shows that app
        // again ("onClose": "back" keeps Pylon open instead).
        if (origin == vplayer::PlayOrigin::Launch && launch_exit_) {
            player->set_on_leave([this](Ui &, std::function<void()> release, const std::string &notice) {
                quit_after_player(std::move(release), notice);
            });
        }
        if (!group.empty()) player->set_group(group);
        // A "pip" launch's file plays in the box; one another app sends later (a relaunch) on the whole
        // screen, a card again if the box shows.
        if (origin == vplayer::PlayOrigin::Launch && pip_launch_) {
            pip_launch_ = false;
            player->enable_pip([this](bool in_box, const wnk::Rect &box) { return pip_window(in_box, box); });
        } else if (floating_) {
            pip_window(false, wnk::Rect{});
        }
        for (const auto &[path, sub] : pending_subtitles_) player->add_subtitle_for(path, sub);
        pending_subtitles_.clear();
        if (pending_panel_ >= 0) player->open_panel_when_playing(pending_panel_);
        if (pending_at_ms_ >= 0) player->start_at(pending_at_ms_);
        pending_panel_ = -1;
        pending_at_ms_ = -1;
        // The black screen of a {"play": ...} launch goes as the player comes: the push hides the home
        // screen in the same frame, so it is never drawn.
        if (main_->covered()) {
            main_->uncover(ui, true);
            WNK_LOGI(kCat, "launch cover lifted: player");
        }
        nav_->push(ui, std::move(player));
    }

    // The picture viewer on queue[index], the list's other pictures for left/right. One already open
    // (a relaunch) is replaced, as a player is.
    void open_viewer(Ui &ui, std::vector<wnk::platform::FileEntry> queue, size_t index,
                     vplayer::PlayOrigin origin = vplayer::PlayOrigin::Ui) {
        if (queue.empty()) return;
        if (auto *open = dynamic_cast<vplayer::ImageViewerScreen *>(nav_->top())) {
            open->set_on_leave(nullptr);
            open->close(ui);
        } else if (auto *open_player = dynamic_cast<vplayer::PlayerScreen *>(nav_->top())) {
            open_player->set_on_leave(nullptr);
            open_player->close(ui);
        }
        auto viewer = std::make_unique<vplayer::ImageViewerScreen>(services_, image_loader(), std::move(queue), index);
        // Sent by another app (the system player's payload): leaving quits, back to that app.
        if (origin == vplayer::PlayOrigin::Launch && launch_exit_)
            viewer->set_on_leave([this](Ui &) { quit_after_player([] {}, ""); });
        if (main_->covered()) {
            main_->uncover(ui, true);
            WNK_LOGI(kCat, "launch cover lifted: picture viewer");
        }
        nav_->push(ui, std::move(viewer));
    }

    // The picture loader, made on first use (it reads its cache folder): ready-made pictures in the
    // app's "stills" folder.
    std::shared_ptr<vplayer::ImageLoader> image_loader() {
        if (!images_) {
            const std::string dir = app_dir_for(*services_.ctx, "stills");
            images_ = std::make_shared<vplayer::ImageLoader>(dir, still_limits(dir), services_.ctx->dispatcher());
            if (engine_) images_->set_vlc(engine_->instance());
        }
        return images_;
    }

    // A player another app started was left: release the playback, then store the history (both on
    // one worker, in that order: on_stop destroys libVLC, and the pool drops queued work when the app
    // shuts down), show `notice` as the TV's own notification, and quit once all of it is done.
    void quit_after_player(std::function<void()> release, const std::string &notice) {
        auto &ctx = *services_.ctx;
        auto pending = std::make_shared<int>(notice.empty() ? 1 : 2);
        auto done = [&ctx, pending] {
            if (--*pending > 0) return;
            WNK_LOGI(kCat, "player closed (launched by another app): quitting");
            ctx.quit("closed after a direct launch");
        };
        if (!notice.empty()) ctx.system_toast(notice, [done](bool) { done(); });
        auto save = history_.save_job();
        wnk::async::run_then_post<bool>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), wnk::async::CancellationToken{},
            [release = std::move(release), save = std::move(save)](const wnk::async::CancellationToken &) {
                release();
                if (save) save();
                return true;
            },
            [done](bool) { done(); });
    }

    // Launch parameters (SAM's JSON): {"browse": "/tmp/usb/sda/sda1/Movies"} opens Browse there.
    void apply_launch_params(wnk::app::Context &ctx, const std::string &params_json) {
        if (params_json.empty()) return;
        // As they came (the logger masks query values): what other apps send, the system player's
        // callers (dmr, asm) among them.
        WNK_LOGI(kCat, "launch parameters: %s%s", params_json.substr(0, 1500).c_str(), params_json.size() > 1500 ? "…" : "");
        const auto j = nlohmann::json::parse(params_json, nullptr, false);
        if (!j.is_object()) return;
        // {"vlcOptions": [":no-audio", ...]}: per-media libVLC options for the next plays (debugging).
        vlc_options_.clear();
        if (auto it = j.find("vlcOptions"); it != j.end() && it->is_array()) {
            for (const auto &o : *it)
                if (o.is_string()) vlc_options_.push_back(o.get<std::string>());
        }
        // {"coreDump": true}: core dumps for this run, a crash to look into (else off, as main() set).
        {
            const auto it = j.find("coreDump");
            const bool want = it != j.end() && it->is_boolean() && it->get<bool>();
            if (want != core_dumps_on) {
                const bool done = set_core_dumps(want);
                WNK_LOGI(kCat, "core dumps: %s%s", want ? "on" : "off", done ? "" : " (failed)");
            }
        }
        // {"debugLog": true}: the debug lines (keys, the time from a press to the screen) for this run.
        if (auto it = j.find("debugLog"); it != j.end() && it->is_boolean() && it->get<bool>()) {
            if (auto *log = wnk::log::default_logger(); log != nullptr && log->level() != wnk::log::Level::Debug) {
                log->set_level(wnk::log::Level::Debug);
                WNK_LOGI(kCat, "debug log: on");
            }
        }
        // {"vlcDebug": ["dvdnav", "main"]}: those VLC modules' debug messages into the event log.
        if (auto it = j.find("vlcDebug"); it != j.end() && it->is_array()) {
            std::vector<std::string> modules;
            for (const auto &m : *it)
                if (m.is_string()) modules.push_back(m.get<std::string>());
            vplayer::set_vlc_debug_modules(std::move(modules));
        }
        // {"at": seconds}: start the "play" file there.
        if (auto it = j.find("at"); it != j.end() && it->is_number()) pending_at_ms_ = static_cast<int64_t>(it->get<double>() * 1000);
        // {"decoder": "software" | "hardware"}: force an engine for the next plays (testing).
        if (auto it = j.find("decoder"); it != j.end() && it->is_string()) decoder_ = it->get<std::string>();
        // {"playlist": "https://…/list.m3u"}: add the list to the Playlists tab and open it (testing).
        if (auto it = j.find("playlist"); it != j.end() && it->is_string() && main_ != nullptr) {
            main_->go(ctx.ui(), Tab::Playlists);
            main_->playlists().add_address(ctx.ui(), "", it->get<std::string>());
        }
        // {"settings": true}: open Settings (for checking it on a TV without a remote).
        if (auto it = j.find("settings"); it != j.end() && it->is_boolean() && it->get<bool>()) show_settings(ctx.ui());
        // {"panel": "audio" | "subtitles" | "video" | "playback" | "queue" | "info" | "player"}: open the player's
        // panel on that tab once the file plays (with "play"; for checking the panel on a TV without a
        // remote).
        if (auto it = j.find("panel"); it != j.end() && it->is_string()) {
            const std::string t = it->get<std::string>();
            const char *tabs[] = {"audio", "subtitles", "video", "playback", "queue", "info", "player"};
            for (int i = 0; i < 7; ++i)
                if (t == tabs[i]) pending_panel_ = i;
        }
        if (auto it = j.find("play"); it != j.end() && it->is_string()) {
            // {"play": "/tmp/usb/sda/sda1/Film.mkv"}: straight into the player.
            wnk::platform::FileEntry e;
            e.path = it->get<std::string>();
            // A URL's name: its last path segment, decoded, without the query (TorrServer's
            // "/stream/%D0%92...mkv?link=...&play"); a local path's file name as it is.
            e.name = vplayer::location_name(e.path);
            // {"title": "..."}: the caller's name for it (Lampa knows the film's), shown instead.
            if (auto t = j.find("title"); t != j.end() && t->is_string() && !t->get<std::string>().empty())
                e.name = t->get<std::string>();
            // {"queue": [{"url": ..., "title": ...}, ...], "index": n, "group": "..."}: the caller's list
            // with "play" in it (Lampa's plugin: a series' episodes on TorrServer) as the player's
            // queue, for previous/next and playing the next one on. Without one, or when "play" is
            // not in it, the file alone, as before.
            LaunchPlay l{{e}, 0, {}};
            if (auto q = vplayer::parse_launch_queue(params_json); !q.queue.empty())
                l = {std::move(q.queue), q.index, std::move(q.group)};
            start_launch(ctx, j, std::move(l));
        } else if (auto it = j.find("payload"); it != j.end()) {
            // {"payload": [{"fullPath": ..., "fileName": ..., "lastPlayPosition": ...}, ...]}: the TV's
            // own player's parameters (Lampa's "WebOS" player, the TV's DLNA renderer and USB manager),
            // when Pylon stands in for it (scripts/default-player.sh).
            auto q = vplayer::parse_payload_launch(params_json);
            if (q.queue.empty()) {
                WNK_LOGI(kCat, "launch: the system player's payload holds nothing Pylon plays");
            } else {
                WNK_LOGI(kCat, "launch: the system player's payload, %zu %s", q.queue.size(), q.pictures ? "pictures" : "files");
                if (pending_at_ms_ < 0 && q.at_ms > 0) pending_at_ms_ = q.at_ms;
                pending_subtitles_ = std::move(q.subtitles);
                start_launch(ctx, j, LaunchPlay{std::move(q.queue), q.index, {}, q.pictures});
            }
        }
        if (auto it = j.find("browse"); it != j.end() && it->is_string()) {
            WNK_LOGI(kCat, "launch: browse %s", it->get<std::string>().c_str());
            main_->browse_to(ctx.ui(), it->get<std::string>());
        }
    }

    // Where thumbnails are kept: beside the app where the TV lets it write (as the kit's HTTP cache),
    // else until reboot under /tmp; ~/.cache on a desktop.
    static std::string thumbnail_dir(wnk::app::Context &ctx) { return app_dir_for(ctx, "thumbs"); }

    // A writable folder of the app's own (`name` under its state folder; /tmp when that is not
    // writable), created; empty when none is.
    static std::string app_dir_for(wnk::app::Context &ctx, const std::string &name) {
        return ::app_dir_for(ctx.launch().app_dir, ctx.launch().app_id, name);
    }

    // Settings → Subtitle downloads: the OpenSubtitles API key and account.
    void set_up_subtitles(Ui &ui) {
        auto d = std::make_unique<wnk::ui::Dialog>(
            tr("Subtitle downloads"),
            tr("Pylon searches OpenSubtitles with your own free account: sign up at opensubtitles.com, then under "
               "your profile create an API consumer for its key. Free accounts can download a few subtitles a day."));
        const auto &a = services_.subtitles_account;
        auto &key = d->body().add<wnk::ui::TextField>(tr("API key"));
        key.set_text(a.api_key);
        auto &user = d->body().add<wnk::ui::TextField>(tr("User name"));
        user.set_text(a.username);
        auto &pass = d->body().add<wnk::ui::TextField>(tr("Password"));
        pass.set_password(true);
        pass.set_text(a.password);
        d->add_button(tr("Save"), [this, &key, &user, &pass](Ui &u) {
            vplayer::opensubs::Account n{key.text(), user.text(), pass.text()};
            if (!n.configured()) {
                u.toast(tr("All three are needed: the API key, the user name and the password."));
                return;
            }
            services_.set_subtitles_account(n);
            u.toast(tr("Subtitle downloads set up for {name}", {{"name", n.username}}));
        });
        if (a.configured())
            d->add_button(tr("Remove"), [this](Ui &u) {
                services_.set_subtitles_account({});
                u.toast(tr("Subtitle downloads turned off"));
            });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    // The subtitle-download account in use (and the client for it).
    void use_subtitles_account(const vplayer::opensubs::Account &a) {
        services_.subtitles_account = a;
        services_.subtitles = a.configured() ? std::make_shared<vplayer::opensubs::Client>(services_.ctx->http(), a) : nullptr;
        if (services_.subtitles_dir.empty()) services_.subtitles_dir = app_dir_for(*services_.ctx, "subtitles");
    }

    void show_settings(Ui &ui) {
        auto screen = std::make_unique<vui::SettingsScreen>();
        vui::SettingsScreen &settings_screen = *screen;
        auto &body = settings_screen.body();
        auto section = [&settings_screen](const char *title) { settings_screen.section(tr(title)); };
        section(N_("Appearance"));
        // The UI language: the TV's, or one of the embedded catalogs' (their own names). Applied at the
        // next start: the screens are built in the language once.
        {
            const auto &ui_langs = vplayer::ui_languages();
            std::vector<std::string> names{tr("System language")};
            int at = 0;
            for (size_t i = 0; i < ui_langs.size(); ++i) {
                names.push_back(ui_langs[i].native_name);
                if (settings_.ui_language == ui_langs[i].tag) at = static_cast<int>(i) + 1;
            }
            body.add<vui::CachedChoice>(tr("Language"), names, at, [this](Ui &u, int i) {
                const std::string tag = i == 0 ? std::string() : vplayer::ui_languages()[static_cast<size_t>(i - 1)].tag;
                if (tag == settings_.ui_language) return;
                settings_.ui_language = tag;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
                WNK_LOGI(kCat, "ui language set to %s", tag.empty() ? "the TV's" : tag.c_str());
                u.toast(tr("The new language shows the next time Pylon starts."));
            });
        }
        // The colour theme: built-in, all dark. Applied at the next start, as the language: the kit
        // takes its theme once and the screens take their colours when they are built.
        {
            std::vector<std::string> names;
            for (const auto &p : vui::palettes()) names.push_back(tr(p.name));
            body.add<vui::CachedChoice>(tr("Theme"), names, vui::palette_index(settings_.theme), [this](Ui &u, int i) {
                const std::string id = vui::palettes()[static_cast<size_t>(i)].id;
                if (id == vui::find_palette(settings_.theme).id) return;
                settings_.theme = id;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
                const auto &launch = services_.ctx->launch();
                const bool copied = vui::write_theme_cache(theme_cache_dir(launch.app_dir, launch.app_id), id);
                WNK_LOGI(kCat, "theme set to %s (%s)", id.c_str(), copied ? "copied for the next start" : "copy not written");
                u.toast(id == vui::palette().id ? tr("Pylon shows this theme now.")
                                                : tr("The new theme shows the next time Pylon starts."));
            }).set_description(tr("The colours of the screens and the player's panel"));
        }
        // The background and the text's colour (ui/palette.hpp): from the next start, as the theme.
        body.add<wnk::ui::Toggle>(tr("Solid background"), settings_.solid_background, [this](Ui &u, bool on) {
                if (on == settings_.solid_background) return;
                settings_.solid_background = on;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
                const bool copied = vui::write_solid_background_cache(prefs_dir_, on);
                WNK_LOGI(kCat, "background %s (%s)", on ? "solid" : "accents", copied ? "copied for the next start" : "copy not written");
                if (u.toast_visible()) return;
                u.toast(on != vui::glass_look() ? tr("Pylon shows this now.") : tr("The change shows the next time Pylon starts."));
            }).set_description(tr("Off: the theme's colours glow behind the screens"));
        {
            std::vector<std::string> names;
            std::vector<uint32_t> rgbs;
            for (const auto &c : vui::text_colours()) {
                names.push_back(tr(c.name));
                rgbs.push_back(c.rgb);
            }
            body.add<vui::ColourChoice>(tr("Text colour"), names, rgbs, vui::text_colour_index(settings_.text_colour),
                                        [this](Ui &u, int i) {
                const std::string id = vui::text_colours()[static_cast<size_t>(i)].id;
                if (id == vui::find_text_colour(settings_.text_colour).id) return;
                settings_.text_colour = id;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
                const bool copied = vui::write_text_colour_cache(prefs_dir_, id);
                WNK_LOGI(kCat, "text colour %s (%s)", id.c_str(), copied ? "copied for the next start" : "copy not written");
                if (u.toast_visible()) return;
                u.toast(id == vui::text_colour().id ? tr("Pylon shows this now.") : tr("The change shows the next time Pylon starts."));
            }).set_description(tr("The interface's text; subtitles keep their own"));
        }
        // The interface's font: a screen of its own (Pylon's fonts and the TV's), from the next start.
        {
            const std::string app_dir = services_.ctx->launch().app_dir;
            auto &row = body.add<wnk::ui::ValueRow>(
                tr("Font"), vplayer::font_choice_name(app_dir, vplayer::parse_font_choice(settings_.ui_font)));
            row.set_description(tr("The interface's text: Pylon's fonts or the TV's own"));
            row.set_on_click([this, r = &row](Ui &u) { show_fonts(u, *r); });
        }
        // The focus's colour and transparency (the fill of what is focused, the ring round buttons): at
        // once (KIT-GAP(live-theme)), and copied for the next start's first frame.
        {
            std::vector<std::string> names;
            std::vector<uint32_t> rgbs;
            for (const auto &c : vui::focus_colours()) {
                names.push_back(tr(c.name));
                rgbs.push_back(c.rgb);
            }
            body.add<vui::ColourChoice>(tr("Focus colour"), names, rgbs, vui::focus_colour_index(settings_.focus_colour),
                                        [this](Ui &u, int i) {
                const std::string id = vui::focus_colours()[static_cast<size_t>(i)].id;
                if (id == vui::find_focus_colour(settings_.focus_colour).id) return;
                settings_.focus_colour = id;
                set_focus(u);
            }).set_description(tr("What is focused, in the player too"));
            body.add<wnk::ui::Slider>(tr("Focus transparency"), 0, static_cast<float>(vui::kFocusTransparencyMax),
                                      static_cast<float>(vui::kFocusTransparencyStep),
                                      static_cast<float>(settings_.focus_transparency),
                                      [this](Ui &u, float v) {
                const int t = vui::clamp_focus_transparency(static_cast<int>(std::lround(v)));
                if (t == settings_.focus_transparency) return;
                settings_.focus_transparency = t;
                set_focus(u);
            }).set_format([](float v) { return std::to_string(std::lround(v)) + " %"; });
        }
        // Where toasts show (toast_place.hpp): from the next start, as the theme. A note only when none
        // shows, so going through the places does not queue them.
        body.add<vui::CachedChoice>(tr("Notification position"),
                                  std::vector<std::string>{tr("Default"), tr("Bottom centre"), tr("Bottom left"),
                                                           tr("Bottom right"), tr("Top centre"), tr("Top left"),
                                                           tr("Top right")},
                                  settings_.toast_place, [this](Ui &u, int i) {
                                      if (i == settings_.toast_place) return;
                                      settings_.toast_place = i;
                                      vplayer::save_settings(store_, settings_, services_.ctx->pool());
                                      const bool copied = vplayer::write_toast_place_cache(prefs_dir_, i);
                                      WNK_LOGI(kCat, "toast place: %s from the next start (%s)", vplayer::toast_place_id(i),
                                               copied ? "copied" : "copy not written");
                                      if (u.toast_visible()) return;
                                      u.toast(i == services_.toast_place ? tr("Notifications show here.")
                                                                         : tr("The new position shows the next time Pylon starts."));
                                  })
            .set_description(tr("Default: above the player's controls"));
        section(N_("Playback"));
        const std::vector<std::string> decoders = {tr("Automatic (the TV's decoder when it can)"), tr("Software (VLC) only")};
        body.add<vui::CachedChoice>(tr("Decoder"), decoders, settings_.software_only ? 1 : 0, [this](Ui &, int i) {
            settings_.software_only = i == 1;
            decoder_ = settings_.software_only ? "software" : "auto";
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        });
        body.add<wnk::ui::Toggle>(tr("Continue where I stopped"), settings_.resume, [this](Ui &, bool on) {
            settings_.resume = on;
            history_.set_resume(on);
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        });
        body.add<wnk::ui::Toggle>(tr("Disc menus (DVD and Blu-ray images)"), settings_.disc_menus, [this](Ui &, bool on) {
            settings_.disc_menus = on;
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        });
        std::vector<std::string> intervals;
        for (const int v : vplayer::slideshow_intervals()) intervals.push_back(tr("{seconds} s", {{"seconds", std::to_string(v)}}));
        body.add<vui::CachedChoice>(tr("Slideshow interval"), intervals,
                                  vplayer::nearest_index(vplayer::slideshow_intervals(), settings_.slideshow_s),
                                  [this](Ui &, int i) {
                                      settings_.slideshow_s = vplayer::slideshow_intervals()[static_cast<size_t>(i)];
                                      vplayer::save_settings(store_, settings_, services_.ctx->pool());
                                  });
        section(N_("Subtitles"));
        // Subtitle downloads: the viewer's own OpenSubtitles account and API key. How subtitles look
        // is set in the player, where the change shows on the picture.
        body.add<wnk::ui::ValueRow>(tr("Subtitle downloads"),
                                         services_.subtitles_account.configured() ? "OpenSubtitles · " + services_.subtitles_account.username
                                                                                   : tr("Not set up"),
                                         [this](Ui &u) { set_up_subtitles(u); })
            .set_description(tr("Size, colour, outline and position: in the player, its panel's Player tab"));
        {
            std::vector<std::string> names;
            for (const auto &e : vplayer::subtitle_encodings()) names.push_back(tr(e.label));
            body.add<vui::CachedChoice>(tr("Subtitle text encoding"), names,
                                      vplayer::subtitle_encoding_index(settings_.subtitle_encoding), [this](Ui &, int i) {
                                          settings_.subtitle_encoding =
                                              vplayer::subtitle_encodings()[static_cast<size_t>(i)].name;
                                          vplayer::save_settings(store_, settings_, services_.ctx->pool());
                                      })
                .set_description(tr("For subtitle files that show the wrong letters. Automatic: from the subtitle language"));
        }
        section(N_("Audio and languages"));
        body.add<vui::CachedChoice>(tr("Audio to the TV"),
                                       std::vector<std::string>{tr("Automatic (as it is, or AC-3)"), tr("Always decoded (PCM)")},
                                       settings_.audio_pcm ? 1 : 0, [this](Ui &, int i) {
                                           settings_.audio_pcm = i == 1;
                                           vplayer::save_settings(store_, settings_, services_.ctx->pool());
                                       });
        // Languages: the audio track, and whether (and which) subtitles start on.
        const auto &langs = vplayer::languages();
        std::vector<std::string> audio_names{tr("As the file says")},
            sub_names{tr("As the file says"), tr("Always on (first track)")};
        int audio_at = 0, sub_at = settings_.subtitle_language == "any" ? 1 : 0;
        for (size_t i = 0; i < langs.size(); ++i) {
            audio_names.push_back(tr(langs[i].name));
            sub_names.push_back(tr(langs[i].name));
            if (settings_.audio_language == langs[i].code) audio_at = static_cast<int>(i) + 1;
            if (settings_.subtitle_language == langs[i].code) sub_at = static_cast<int>(i) + 2;
        }
        body.add<vui::CachedChoice>(tr("Audio language"), audio_names, audio_at, [this](Ui &, int i) {
            settings_.audio_language = i == 0 ? std::string() : vplayer::languages()[static_cast<size_t>(i - 1)].code;
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        });
        body.add<vui::CachedChoice>(tr("Subtitle language"), sub_names, sub_at, [this](Ui &, int i) {
            settings_.subtitle_language = i == 0   ? std::string()
                                          : i == 1 ? std::string("any")
                                                   : vplayer::languages()[static_cast<size_t>(i - 2)].code;
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        });
        section(N_("Clock"));
        // The clock on the main screen and in Search (not the player's: that is set in the player).
        // It stays in the band above the top bar or below the page whatever the size and distances.
        // Shown on this screen too (it covers the main one), so a change shows at once.
        settings_screen.set_clock(settings_.ui_clock);
        auto clock_changed = [this, ss = &settings_screen](const std::function<void(vplayer::UiClock &)> &change) {
            change(settings_.ui_clock);
            main_->set_clock(settings_);
            ss->set_clock(settings_.ui_clock);
            vplayer::save_settings(store_, settings_, services_.ctx->pool());
        };
        const vplayer::UiClock &uc = settings_.ui_clock;
        body.add<vui::CachedChoice>(tr("Clock"), std::vector<std::string>{tr("Off"), tr("White"), tr("Theme colour")}, uc.mode,
                                  [clock_changed](Ui &, int i) { clock_changed([i](vplayer::UiClock &c) { c.mode = i; }); });
        body.add<vui::CachedChoice>(tr("Clock position"),
                                  std::vector<std::string>{tr("Top left"), tr("Top right"), tr("Bottom left"), tr("Bottom right")},
                                  (uc.bottom ? 2 : 0) + (uc.right ? 1 : 0), [clock_changed](Ui &, int i) {
                                      clock_changed([i](vplayer::UiClock &c) {
                                          c.right = i % 2 == 1;
                                          c.bottom = i >= 2;
                                      });
                                  });
        body.add<vui::CachedChoice>(tr("Clock size"), std::vector<std::string>{tr("Small"), tr("Medium"), tr("Large")}, uc.size,
                                  [clock_changed](Ui &, int i) { clock_changed([i](vplayer::UiClock &c) { c.size = i; }); });
        body.add<wnk::ui::Slider>(tr("Clock transparency"), 0, 90, 10, static_cast<float>(uc.transparency),
                                  [clock_changed](Ui &, float v) {
                                      clock_changed([v](vplayer::UiClock &c) { c.transparency = static_cast<int>(std::lround(v)); });
                                  })
            .set_format([](float v) { return std::to_string(std::lround(v)) + " %"; });
        // The time format: its own, as the player's clock has (the same choices).
        body.add<vui::CachedChoice>(tr("Clock format"), std::vector<std::string>{"HH:MM", "H:MM"}, uc.leading_zero ? 0 : 1,
                                  [clock_changed](Ui &, int i) {
                                      clock_changed([i](vplayer::UiClock &c) { c.leading_zero = i == 0; });
                                  });
        body.add<wnk::ui::Toggle>(tr("AM/PM"), uc.ampm, [clock_changed](Ui &, bool on) {
                clock_changed([on](vplayer::UiClock &c) { c.ampm = on; });
            })
            .set_description(tr("12-hour time"));
        auto px_names = [](const std::vector<int> &list) {
            std::vector<std::string> out;
            for (const int v : list) out.push_back(std::to_string(v) + " px");
            return out;
        };
        body.add<vui::CachedChoice>(tr("Clock distance from the side"), px_names(vplayer::ui_clock_side_margins()),
                                  vplayer::nearest_index(vplayer::ui_clock_side_margins(), uc.margin_x),
                                  [clock_changed](Ui &, int i) {
                                      clock_changed([i](vplayer::UiClock &c) {
                                          c.margin_x = vplayer::ui_clock_side_margins()[static_cast<size_t>(i)];
                                      });
                                  });
        body.add<vui::CachedChoice>(tr("Clock distance from the top or bottom"), px_names(vplayer::ui_clock_edge_margins()),
                                  vplayer::nearest_index(vplayer::ui_clock_edge_margins(), uc.margin_y),
                                  [clock_changed](Ui &, int i) {
                                      clock_changed([i](vplayer::UiClock &c) {
                                          c.margin_y = vplayer::ui_clock_edge_margins()[static_cast<size_t>(i)];
                                      });
                                  })
            .set_description(tr("Kept clear of the top bar and the page at any size"));
        section(N_("Root"));
        body.add<wnk::ui::Toggle>(tr("Share USB drives with root"), settings_.root_usb_share, [this](Ui &, bool on) {
                settings_.root_usb_share = on;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
            })
            .set_description(tr("Runs scripts/usb-mount.sh"));
        body.add<wnk::ui::Toggle>(tr("Open Pylon instead of the TV's Media Player"), settings_.replace_tv_player,
                                  [this](Ui &, bool on) {
                                      settings_.replace_tv_player = on;
                                      run_tv_player_script(*services_.ctx, on);
                                  })
            .set_description(tr("Runs scripts/default-player.sh"));
        body.add<wnk::ui::Toggle>(tr("Survival mode"), settings_.survival_mode, [this](Ui &, bool on) {
                settings_.survival_mode = on;
                vplayer::save_settings(store_, settings_, services_.ctx->pool());
                run_survival_script(*services_.ctx, on);
            })
            .set_description(tr("Other apps close first when the TV needs memory. Runs scripts/survival-mode.sh"));
        // Pylon as it was when installed (reset_everything), after a question.
        section(N_("Clean start"));
        body.add<wnk::ui::ValueRow>(tr("Reset all settings"), std::string(), [this](Ui &u) { confirm_reset(u); })
            .set_description(tr("Settings, the player, Root, history, network shares, playlists and saved passwords"));
        settings_screen.add_link(tr("About Pylon"), [this](Ui &u) { show_about(u); });
        nav_->push(ui, std::move(screen));
    }

    void confirm_reset(Ui &ui) {
        auto d = std::make_unique<Dialog>(
            tr("Reset all settings"),
            tr("Pylon goes back to how it was when installed: every setting and the player's look, the Root "
               "changes (the TV's own Media Player comes back), play history, saved network shares, "
               "playlists and saved passwords. Then Pylon closes."));
        d->add_button(tr("Reset"), [this](Ui &u) { reset_everything(u); });
        d->add_button(tr("Cancel"));
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    // Settings → Reset all settings: every setting (the player's too) back to its default, the TV's
    // Media Player back if Pylon stands in for it, and what Pylon kept gone: history, network shares,
    // playlists, saved passwords, the copies for the next start and the caches. Then Pylon closes:
    // default-player.sh closes it itself when it runs, else it quits a moment after saying so. Fonts a
    // user put in fonts/ stay, as the app's own files do.
    void reset_everything(Ui &ui) {
        if (reset_running_) return;
        reset_running_ = true;
        auto &ctx = *services_.ctx;
        WNK_LOGI(kCat, "reset: everything, as after install");
        if (background_) background_->close(ui);  // its last position is recorded before the history goes
        const bool tv_player = settings_.replace_tv_player || vplayer::tv_player_replaced(read_file("/proc/1/mounts"));
        if (settings_.survival_mode) run_survival_script(ctx, false);
        settings_ = vplayer::AppSettings{};  // USB sharing off too: its mounts stay till a restart
        std::vector<std::string> dirs;
        for (const char *name : {"prefs", "thumbs", "stills", "subtitles", "tags"})
            if (const std::string d = app_dir_for(ctx, name); !d.empty()) dirs.push_back(d);
        wnk::async::run_then_post<std::string>(
            ctx.pool(), ctx.dispatcher(), lifetime_.weak(), cancel_.token(),
            [store = store_, history = history_.clear_job(), dirs](const wnk::async::CancellationToken &) {
                if (history) history();
                int keys = 0;
                if (store != nullptr) {
                    for (const char *key : {"settings", "net.places", "playlists.saved", "playlists.mine"})
                        if (store->remove(key) == wnk::storage::Status::Ok) ++keys;
                    wnk::storage::SecretStore secrets(*store, wnk::storage::luna_keymanager3(), kSecretsKey);
                    for (const char *name : {kSubtitlesAccount, "vlc.signins"})
                        if (secrets.remove(name) == wnk::storage::SecretStatus::Ok) ++keys;
                }
                size_t files = 0;
                for (const auto &d : dirs) files += vplayer::empty_folder(d);
                return std::to_string(keys) + " stored entries and " + std::to_string(files) + " files removed";
            },
            [this, tv_player](std::string what) {
                WNK_LOGI(kCat, "reset: %s", what.c_str());
                if (tv_player) {
                    WNK_LOGI(kCat, "reset: the TV's Media Player back");
                    run_tv_player_script(*services_.ctx, false);  // closes Pylon
                    return;
                }
                services_.ctx->ui().toast(tr("Pylon is reset and closes now."));
                quit_at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
            });
    }

    void show_about(Ui &ui) {
        std::string msg;
        if (!vlc_info_) {
            msg = tr("libVLC is still starting.");
        } else if (vlc_info_->available) {
            msg = tr("Playback engine: libVLC {version}, started in {ms} ms.",
                     {{"version", vlc_info_->version}, {"ms", std::to_string(vlc_info_->init_time.count())}});
        } else {
            msg = tr("libVLC is not available: {error}", {{"error", vlc_info_->error}});
        }
        msg += "\n" + tr("Pylon uses libVLC (LGPL) and is not affiliated with VideoLAN.");
        msg += "\nModded by etix";
        auto d = std::make_unique<Dialog>(tr("About Pylon"), msg);
        d->add_button(tr("Close"));
        vplayer::ui::show_dialog(ui, std::move(d));
    }

    // A click on the rail's mark: the version, and libVLC's once it has started. Only names and numbers,
    // so not translated. Not again while a toast shows (clicks would queue them).
    void show_version(Ui &ui) {
        if (ui.toast_visible()) return;
        std::string text = "Pylon " VPLAYER_VERSION " (etix mod)";
        if (vlc_info_ && vlc_info_->available && !vlc_info_->version.empty())
            text += " · libVLC " + vlc_info_->version.substr(0, vlc_info_->version.find(' '));  // no code name
        ui.toast(text);
    }

    wnk::async::Lifetime lifetime_;
    wnk::async::CancellationSource cancel_;
    std::unique_ptr<wnk::storage::KeyValueStore> pylon_store_;  // Pylon's own, under another ID
    wnk::storage::KeyValueStore *store_ = nullptr;               // that one, else the kit's
    vplayer::Services services_;
    Navigator *nav_ = nullptr;
    MainScreen *main_ = nullptr;
    std::unique_ptr<vplayer::PlayerScreen> background_;  // music playing while the viewer browses
    std::shared_ptr<vplayer::VlcEngine> engine_;
    std::unique_ptr<vplayer::VlcDialogs> dialogs_;
    std::unique_ptr<vplayer::Thumbnails> thumbnails_;
    std::shared_ptr<vplayer::ImageLoader> images_;  // the picture viewer's (image_loader())
    vplayer::PlayHistory history_;
    vplayer::RootUsbShare root_usb_;
    vplayer::AppSettings settings_;
    bool settings_loaded_ = false;
    StartFont start_font_;
    std::chrono::steady_clock::time_point font_trial_since_;
    std::optional<std::vector<vplayer::FontFamily>> font_families_;  // Settings → Font, the player's panel: found once
    bool font_scan_running_ = false;
    bool reset_running_ = false;                                    // reset_everything
    std::optional<std::chrono::steady_clock::time_point> quit_at_;  // and when it quits
    std::string prefs_dir_;  // the copies for the next start (prefs_copy.hpp), from on_start
    vplayer::compat::RepeatFilter key_filter_;  // on_key, KIT-GAP(late-release)
    int dropped_released_ = 0, dropped_frame_ = 0;  // on_key: repeats dropped since the last key-up
    std::chrono::steady_clock::time_point press_at_;  // on_key: the last press, for on_frame's log
    int press_frames_ = -1;                           // frame hooks since it; -1: logged
    std::chrono::steady_clock::time_point last_input_, last_frame_;  // pace_frame
    std::chrono::steady_clock::time_point frames_since_;            // pace_frame: the minute's start
    int frames_rest_ = 0, frames_input_ = 0, frames_player_ = 0;     // frames this minute, by mode
    float quicken_s_ = 1;        // on_frame: since the screens' scrolling was last quickened
    std::vector<std::function<void(vplayer::AppSettings &)>> early_changes_;  // made before they were read
    std::vector<vplayer::MyPlaylist> my_playlists_;
    std::optional<vplayer::VlcInfo> vlc_info_;
    std::optional<LaunchPlay> pending_play_;
    std::vector<std::string> vlc_options_;
    int pending_panel_ = -1;
    bool launch_exit_ = true;  // a player started by launch parameters quits the app when left
    bool pip_ = false;  // the window is picture in picture (pip.hpp): from the start, or enter_pip
    bool pip_launch_ = false;  // a "pip" launch whose file is not open yet
    bool floating_ = false;  // the window's type now is box_type_ (pip_window)
    std::string box_type_ = vplayer::pip::kWindowType;  // the box's window type: floating, or a "pip" launch's
    bool window_switch_ = false;  // pip_window hid and showed the window: the lifecycle's pause skipped
    std::chrono::steady_clock::time_point refocus_at_{};  // give_focus_back
    vplayer::HwOptions hw_;
    bool hw_available_ = false;
    std::string decoder_ = "auto";
    int64_t pending_at_ms_ = -1;
    std::vector<std::pair<std::string, std::string>> pending_subtitles_;  // (file, subtitle file) from a launch
};

}  // namespace

int main(int argc, char **argv) {
    set_core_dumps(false);  // before anything can crash
    wnk::app::AppConfig config;
    config.fallback_app_id = "com.sostk.vplayer";  // used when $APPID is unset (host runs)
    config.title = "Pylon";
    config.script_env_prefix = "APP_VPLAYER";  // APP_VPLAYER_KEYS=Return,Escape drives the host smoke test
    // The colour theme, before the UI exists: the kit takes its Theme once, before the stored settings
    // can be read (DB8 needs the app registered on the bus first), so from the copy in a file.
    // Where toasts show: the same, the theme takes their height (toast_place.hpp).
    int toast_place = vplayer::kToastDefault;
    float bar_top = 0;  // where the player's bar reaches (its size): the default place keeps above it
    // The interface's font: the kit loads it once too (font_catalog.hpp).
    StartFont font;
    std::string app_dir;
    std::optional<std::string> pip;  // the window type, for picture in picture
    {
        const auto launch = wnk::platform::read_launch_info(argc, argv, config.fallback_app_id);
        const std::string prefs = theme_cache_dir(launch.app_dir, launch.app_id);
        vplayer::ui::set_palette(vplayer::ui::read_theme_cache(prefs));
        vplayer::ui::set_text_colour(vplayer::ui::read_text_colour_cache(prefs));
        vplayer::ui::set_backdrop(vplayer::ui::read_solid_background_cache(prefs));
        const auto focus = vplayer::ui::read_focus_cache(prefs);
        vplayer::ui::set_focus(focus.id, focus.transparency);
        toast_place = vplayer::read_toast_place_cache(prefs);
        bar_top = vplayer::read_bar_top_cache(prefs);
        app_dir = launch.app_dir;
        font = start_font(app_dir, prefs);
        pip = vplayer::pip::window_type(launch.params_json);
    }
    // Picture in picture (pip.hpp): the window's type, focus and input region, before the kit makes it.
    // No pointer at all until the player puts its box there (set_pip_window).
    if (pip) {
        SDL_SetHint("SDL_WEBOS_WINDOW_TYPE", pip->c_str());
        SDL_SetHint("SDL_WEBOS_SURFACE_PROPS", "needFocus=false");
        SDL_SetHint("SDL_WEBOS_INPUT_REGION", "none");
        SDL_SetHint("SDL_VIDEO_EGL_ALLOW_TRANSPARENCY", "1");  // no opaque region: the app below shows
    }
    config.theme = vplayer::ui::make_theme();
    config.theme.toast_bottom = vplayer::toast_bottom_for(
        toast_place, vplayer::toast_default_bottom(bar_top, config.theme.toast_bottom), 1080);  // the kit's canvas
    config.storage = true;
    config.http = true;     // IPTV and playlist addresses, channel logos  // saved servers and addresses, resume points (DB8 on the TV)
    config.font_regular = vplayer::kDefaultFontRegular;
    config.font_bold = vplayer::kDefaultFontBold;
    if (!font.used.empty()) {
        // The kit puts the app's folder before them: the TV's fonts climb out of it (kit_font_path).
        config.font_regular = vplayer::kit_font_path(app_dir, font.used.regular);
        config.font_bold = vplayer::kit_font_path(app_dir, font.used.bold);
        vplayer::ui::set_digit_height(vplayer::clock_digit_height(vplayer::font_file(app_dir, font.used.bold),
                                                                  app_dir + "/" + vplayer::kDefaultFontBold));
    }
    config.double_back_exit = false;  // MainScreen asks for the second Back itself, in the app's language
    // Every frame presented, not only changed ones. On the webOS Hub (.98) a still menu made the next
    // frames block in the swap for 0.2-0.6 s (and the TV handed keys over late), while the player,
    // presenting every frame as video plays, swapped in 15-50 ms. At rest about 30 a second
    // (App::pace_frame).
    config.redraw_on_change = false;
    const bool in_pip = pip.has_value();
    return wnk::app::run(argc, argv, config,
                         [toast_place, font, in_pip] { return std::make_unique<App>(toast_place, font, in_pip); });
}
