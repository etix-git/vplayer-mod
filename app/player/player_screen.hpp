// SPDX-License-Identifier: GPL-3.0-or-later
//
// The full-screen player: the video, a title line, a floating control bar, and a side panel with
// VLC's controls (mockups "3 · Player controls" and "4 · Audio, subtitles, speed").
//
//   Bar:   previous / next file in the folder · −10 s · play/pause · +10 s ·
//          Audio · Subtitles · speed · Picture · More          plus chapter name and "Ends at"
//   Panel: Audio     track, delay, equalizer, volume boost
//          Subtitles track (or off), delay, load a subtitle file from the folder
//          Video     aspect ratio, zoom, deinterlace, picture in picture's corner and size, picture
//                    adjustments, video track
//          Playback  picture in picture (as the bar's button), speed, chapters, A-B repeat, repeat,
//                    play next automatically, sleep timer
//          Queue     shuffle, and the files to play: play one now or next, move it, take it out
//          Info      codecs, sizes, bitrates, frames shown and dropped
//          Player    the control bar's opacity, distance from the screen's edge and how long it
//                    stays (1..10 s with nothing pressed), how text subtitles look, the clock in a
//                    corner (on or off, where, how it looks; all kept in the settings for every
//                    file), what Back does (a second press to close; close or picture in picture),
//                    and a reset of them to the defaults
//
// Remote, controls hidden: Left/Right skip 10 s, OK pauses, Up/Down show the controls. Controls
// shown: Up from the seek bar (their top) hides them.
// Any time: Play/Pause, Rewind/FastForward (30 s), Channel +/- (next/previous file), colour keys
// (red: info, green: speed, yellow: subtitles, blue: audio), Stop/Back leave (Back closes the panel
// first, and may make picture in picture instead). There is no Back button on screen.
#pragma once

#include "player/text_subtitles.hpp"
#include "clock_look.hpp"
#include "pages.hpp"
#include "play_queue.hpp"
#include "player/fonted_subtitle_view.hpp"
#include "player/playback.hpp"
#include "player/video_view.hpp"

#include "wnk/app/wake_lock.hpp"
#include "wnk/media/subtitle_view.hpp"
#include "wnk/platform/files.hpp"
#include "wnk/ui/navigation.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vplayer {

class SeekBar;
class PlayPauseButton;
class PlayerPanel;
class PillButton;
class ClockView;

// Settings that stay for the whole player session (they carry over to the next file).
struct PlayerSettings {
    int64_t audio_delay_ms = 0, subtitle_delay_ms = 0;  // reset per file
    int equalizer = -1;          // preset index, AudioEffects::kCustomEqualizer, -1 off
    std::array<float, 11> eq_bands{};  // the custom equalizer: preamp, then the 10 bands (dB)
    int volume = 100;            // percent, up to 200
    bool normalize = false;      // steadier loudness (VLC's normvol)
    bool widen = false;          // wider stereo (VLC's stereo_widen)
    bool compressor = false, spatializer = false;
    int pitch = 0;               // semitones
    int visual = 0;              // visual_effect_names()
    int stereo = AudioEffects::Stereo;
    AudioEffects effects() const {
        AudioEffects fx;
        fx.equalizer = equalizer;
        fx.bands = eq_bands;
        fx.volume = volume;
        fx.normalize = normalize;
        fx.widen = widen;
        fx.compressor = compressor;
        fx.spatializer = spatializer;
        fx.pitch = pitch;
        fx.visual = visual;
        fx.stereo = stereo;
        return fx;
    }
    AspectMode aspect = AspectMode::Fit;
    int zoom = 100;              // percent
    int crop = 0;                // index into crop_names()
    int rotate = 0;              // quarter turns clockwise (the software path)
    bool mirror = false;
    int deinterlace = 0;         // index into kDeinterlace
    PictureAdjust adjust;
    int speed = 3;               // index into kSpeeds (1×)
    int repeat = 0;              // 0 off, 1 this file, 2 folder
    bool autoplay = true;        // next file in the folder when one ends
    int sleep = 0;               // index into the sleep choices
    float sleep_left_s = 0;      // counting down when > 0
    int64_t a_ms = -1, b_ms = -1;  // A-B repeat
};

class PlayerScreen : public wnk::ui::Screen {
 public:
    // Opens a file: the hardware path unless `software` (the TV refused it, or software is forced).
    using Opener = std::function<std::unique_ptr<Playback>(const wnk::platform::FileEntry &, bool software,
                                                             const AudioEffects &effects)>;

    // `queue` is the folder's playable files and `index` the one to start with.
    PlayerScreen(Services &services, wnk::ui::Navigator &nav, Opener open, std::vector<wnk::platform::FileEntry> queue,
                 size_t index);
    ~PlayerScreen() override;

    void on_show(wnk::ui::Ui &ui) override;
    void on_hide(wnk::ui::Ui &ui) override;
    bool on_back(wnk::ui::Ui &ui) override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void update(wnk::ui::Ui &ui, float dt) override;

    // ---- used by the controls and the panel ----
    Playback *playback() { return playback_.get(); }
    uint64_t opened() const { return opened_; }  // another value: another file (or the same reopened)
    PlayerSettings &settings() { return settings_; }
    VideoView &video() { return *video_; }
    const wnk::platform::FileEntry &current() const { return queue_.current(); }
    void toggle_pause(wnk::ui::Ui &ui);
    // Home or another app in front: paused (not resumed on return; OK or Play goes on).
    void pause_for_background();
    void skip(wnk::ui::Ui &ui, int64_t delta_ms);
    void go_to(wnk::ui::Ui &ui, int delta);  // next (+1) / previous (-1) file in the queue
    bool has_next() const { return queue_.has_next(); }
    bool has_previous() const { return queue_.has_previous(); }
    // The queue (the panel's Queue tab changes it): after a change, queue_changed() updates the bar.
    PlayQueue &queue() { return queue_; }
    void queue_changed();
    void play_at(wnk::ui::Ui &ui, size_t index);  // the queue's file at `index`, now
    void shuffle_queue();  // before it starts: its file first, the rest in a random order

    // ---- music in the background ----
    // Music from Pylon's own screens keeps playing when Back leaves the player: the screen hands
    // itself to the app (Services::player_to_background), which keeps it out of the screens, calls
    // update() every frame, shows it in the rail and pushes it again to open it. A video next in the
    // queue stops it there (it needs the screen); so do Stop and the end of the queue
    // (Services::background_closed).
    bool can_play_in_background() const;
    bool in_background() const { return background_; }
    bool paused() const { return playback_ && playback_->state() == PlayState::Paused; }
    // The rail's line under the title: the folder (album), or "Paused".
    std::string now_playing_detail() const;
    void open_panel(wnk::ui::Ui &ui, int tab);
    void close_panel(wnk::ui::Ui &ui);
    void set_toast_span(wnk::ui::Ui &ui, bool panel);
    // The subtitles and toasts beside the open panel (its width), or back under the whole picture.
    void place_beside_panel(wnk::ui::Ui &ui, bool open);
    // The picture's aspect mode, zoom and crop (settings()) to the view and the engine.
    void apply_picture();
    void apply_speed();
    // The audio effects changed: applied live where the engine can, else the file reopens here.
    void apply_effects(wnk::ui::Ui &ui);
    void reopen_for_effects(wnk::ui::Ui &ui);
    // The subtitle text encoding (Settings) changed: kept, and the file reopens here with it once the
    // viewer stops stepping through the choices.
    void change_subtitle_encoding(const std::string &name);
    // Settings → Subtitle text encoding ("" Automatic).
    std::string subtitle_encoding() const { return s_.settings != nullptr ? s_.settings->subtitle_encoding : std::string(); }
    void find_sidecars(const std::string &path);
    // "Load a subtitle file": the subtitle files in the playing file's folder (a share's too).
    // A subtitle file from the video's folder: as a track of VLC's, or (second) the second subtitle.
    void offer_subtitle_files(wnk::ui::Ui &ui, bool second = false);
    // "Audio from another file": the audio files in the video's folder (a share's too). The one picked
    // plays as one more audio track, with VLC's audio output: the TV decoder's path reopens the file on
    // the software path for it. It stays for this file (a reopen adds it again).
    void offer_audio_files(wnk::ui::Ui &ui);
    const std::string &added_audio() const { return added_audio_name_; }
    // Teletext pages (Subtitles tab), drawn by VLC over the picture: the controls hide and the remote
    // turns the pages. Up/Down (and P+/P-) a page, Left/Right ten, OK a menu (a page number, the
    // page's coloured links, its index, close), the colour keys the links, Back closes. The TV
    // decoder's path reopens on the software path first.
    void open_teletext(wnk::ui::Ui &ui);
    void close_teletext();
    bool teletext_open() const { return teletext_ > 0; }
    // The second subtitle (text_subtitles.hpp): a text file the screen draws itself, on the side
    // away from the first; it stays for this file (a reopen keeps it).
    void load_second_subtitle(wnk::ui::Ui &ui, const std::string &path, const std::string &name);
    void clear_second_subtitle();
    void place_second_subtitle();  // every frame while it shows
    const std::string &second_subtitle() const { return second_name_; }
    // "Download subtitles": OpenSubtitles with the viewer's account (Settings), the language chosen.
    void download_subtitles(wnk::ui::Ui &ui);
    void search_subtitles(wnk::ui::Ui &ui, const std::string &language);
    void fetch_subtitle(wnk::ui::Ui &ui, const opensubs::Result &result);
    void restart_file(wnk::ui::Ui &ui);  // to 0:00, resume point dropped
    void take_snapshot(wnk::ui::Ui &ui);  // a PNG on the first writable drive
    PlayHistory *history() { return s_.history; }
    std::vector<MyPlaylist> *my_playlists() { return s_.my_playlists; }
    void save_my_playlists() {
        if (s_.save_my_playlists) s_.save_my_playlists();
    }
    wnk::async::WorkerPool &pool() { return s_.ctx->pool(); }
    void refresh_bar();
    // Stops playback (on a worker) and leaves the player; with a leave hook, hands the stop to it.
    void close(wnk::ui::Ui &ui);
    // A player another app started (launch parameter "play"): leaving it does not return to Pylon's
    // screens. The hook gets the playback's release (to run on a worker) and, after an error, a
    // message for the TV's own notification (the app's toast would go with the app). Null: back to
    // Pylon's screens.
    using LeaveHook = std::function<void(wnk::ui::Ui &, std::function<void()> release, const std::string &notice)>;
    void set_on_leave(LeaveHook hook) { on_leave_ = std::move(hook); }
    // The control bar's look (the panel's Player tab): background opacity (percent, 40..100) and its
    // distance from the screen's bottom edge (0..160). set_bar_look applies them at once and stores
    // them when the panel closes.
    int bar_opacity() const { return bar_opacity_; }
    int bar_margin() const { return bar_margin_; }
    void set_bar_look(int opacity, int margin);
    // How long the bar stays while a video plays and nothing is pressed (1..10 s): stored as its look.
    int bar_hide_s() const { return bar_hide_s_; }
    void set_bar_hide_s(int seconds);
    // The −10 s / +10 s buttons beside play (off by default): stored as the bar's look.
    bool skip_buttons() const { return skip_buttons_; }
    void set_skip_buttons(bool on);
    // The play button's colour: 0 none (as the other buttons), 1 white (the default), 2 the theme's
    // accent. Stored as the bar's look.
    int play_colour() const { return play_colour_; }
    void set_play_colour(int colour);
    // The panel's tabs: 0 text (the default), 1 icons, 2 icons and text. Stored with the bar's look.
    int panel_tabs() const { return panel_tabs_; }
    void set_panel_tabs(wnk::ui::Ui &ui, int mode);
    // Closing takes a second Back, the first one asks (on by default); off: the first closes. Stored
    // with the bar's look.
    bool double_back() const { return double_back_; }
    void set_double_back(bool on);
    // The bar's size, percent (50..100; 100, the first look, by default): its buttons, text, seek bar
    // and spacing scaled together. Stored as the bar's look.
    int bar_percent() const { return bar_percent_; }
    void set_bar_percent(int percent);
    float bar_scale() const;
    // How far up the screen the bar reaches, from its size and distance (the toasts' default place
    // keeps above it: toast_place.hpp, from the next start).
    float bar_top() const;
    // The bar shows behind the open panel (its Player tab), to see the change; off: hidden again.
    void set_bar_preview(bool on);
    // How text subtitles look (the same tab): applied at once, while the file plays, and stored with
    // the bar's look.
    const SubtitleLook &subtitle_look() const { return look_; }
    // The subtitles' fonts offered (the panel's Player tab): "As the interface", then the families
    // (Services::font_families); `current` the one in use. `value`: AppSettings::subtitle_font's.
    struct FontOption {
        std::string name, value;
    };
    std::vector<FontOption> subtitle_font_options(int *current) const;
    // The subtitles' font, stored and shown at once (where VLC draws them, from the next line).
    void change_subtitle_font(wnk::ui::Ui &ui, const std::string &value);
    void change_subtitle_look(wnk::ui::Ui &ui, const std::function<void(SubtitleLook &)> &change);
    // The clock in a corner (the same tab): on or off, applied at once, stored with the bar's look.
    // It stays put: the control bar and the panel are drawn over it.
    const ClockLook &clock_look() const { return clock_; }
    void change_clock_look(const std::function<void(ClockLook &)> &change);
    // The bar's, the subtitles' and the clock's look back to the defaults (the same tab), applied and
    // stored at once.
    void reset_player_look(wnk::ui::Ui &ui);
    // Opens the panel on `tab` (0 audio … 4 queue, 5 info, 6 player) once the file plays: launch parameter "panel".
    void open_panel_when_playing(int tab) { pending_panel_ = tab; }
    // Starts the first file at `ms` once it plays (launch parameter "at"; later: resume points).
    void start_at(int64_t ms) { start_at_ms_ = ms; }
    // The queue's name under the title, instead of the folder's (launch parameter "group": the
    // series of a list another app gave, whose URLs have no folder worth showing).
    void set_group(std::string group) { group_ = std::move(group); }
    // A subtitle file (a path or a URL) for the queue's file at `path`, added once that file plays
    // (the system player's "subtitle": a DLNA controller's).
    void add_subtitle_for(std::string path, std::string subtitle) {
        given_subtitles_.emplace_back(std::move(path), std::move(subtitle));
    }
    // ---- picture in picture (pip.hpp) ----
    // The picture in the box (pip_box: the corner and size of the panel's Video tab) and nothing else of
    // the player: enable_pip before the screen shows (the window started as picture in picture), or
    // start_pip from the control bar's button only, never Back (enter_pip:
    // Services::enter_pip makes the window one). `on_change`
    // puts the window in step (its type, input region and focus), at once and at each change; true when
    // that gave it a new surface, where the TV's picture opens again (no toast: the box may be over
    // another app; the software path draws on any). In the box the
    // pointer is all Pylon gets (pip_pointer): a move shows, for a few seconds, a whole-screen button in
    // the top left corner, a close button in the top right one and, while paused, a play button in the
    // middle; they bring the whole screen back (set_pip false), close the player and play on in the box.
    // On the whole screen the player is a plain one: Back closes it, as Stop does.
    using PipHook = std::function<bool(bool in_box, const wnk::Rect &box)>;
    void enable_pip(PipHook on_change);
    void start_pip(wnk::ui::Ui &ui, PipHook on_change);
    void set_pip(wnk::ui::Ui &ui, bool in_box);
    void pip_pointer(wnk::ui::Ui &ui, const wnk::input::PointerEvent &e, wnk::Point at);  // `at`: logical
    // Another app's media took the TV's sound (or the picture too: the box goes black) from the box, or gave
    // them back when it stopped (`taken` false). Taken, the box pauses, and its play button only says so: the
    // TV gives a box nothing while another app plays in front. Back, play goes on; the whole screen always does.
    void pip_media_change(bool taken, bool picture);
    bool pip_enabled() const { return static_cast<bool>(on_pip_); }
    bool can_pip() const;  // a video not in its box now
    void enter_pip(wnk::ui::Ui &ui);
    bool pip() const { return pip_; }
    wnk::Rect pip_box() const;
    // The box's corner and size (the panel's Video tab, for every picture in picture): stored with the
    // player's look, taken at the next return to the box.
    int pip_corner() const { return pip_corner_; }
    int pip_size() const { return pip_size_; }
    void set_pip_place(int corner, int size);

 protected:
    void on_descendant_focused(wnk::ui::Ui &ui, View *child, View *focused) override;

 private:
    // The same file again from where it is, with its tracks and delays; `notice` as a toast (none if empty).
    void reopen(wnk::ui::Ui &ui, const std::string &notice);
    void start(wnk::ui::Ui &ui);           // opens queue_.current()
    void stop_current();                   // releases the playback on a worker
    void apply_session();                  // settings that carry over, once the file plays
    void show_controls(wnk::ui::Ui &ui, bool focus_play);
    void hide_controls(wnk::ui::Ui &ui, const char *why);  // `why` for the log
    void apply_bar_look();
    void apply_subtitle_look(wnk::ui::Ui &ui);  // look_ to the subtitles on screen (both paths)
    void apply_subtitle_font(wnk::ui::Ui &ui);  // the subtitles' font, as a file opens and when changed
    void store_player_look();  // the bar's, the subtitles' and the clock's look into the settings, if changed
    void apply_clock_look();
    void ended(wnk::ui::Ui &ui);
    void to_background(wnk::ui::Ui &ui);
    void remember_position();              // resume point and history, from the current playback
    void update_subtitles(float dt);             // hardware path: styled ASS, the picture's rectangle
    // The picture on the whole screen or in the picture-in-picture box: the view, the engine's box,
    // the background (transparent where the player draws nothing) and the clock.
    void place_picture(wnk::ui::Ui &ui);
    wnk::Rect picture_box() const;  // the box the picture is fitted into: pip_box() or frame()
    void show_pip_buttons(bool on);  // the box's two buttons, for a few seconds

    Services &s_;
    wnk::ui::Navigator &nav_;
    Opener open_;
    PlayQueue queue_;
    std::string group_;  // set_group()
    std::vector<std::pair<std::string, std::string>> given_subtitles_;  // add_subtitle_for()
    std::unique_ptr<Playback> playback_;
    PlayerSettings settings_;
    wnk::app::WakeLock wake_;

    VideoView *video_ = nullptr;
    wnk::ui::ImageView *art_ = nullptr;  // audio: the album's cover
    // Hardware path: subtitles drawn by the app over the TV's picture (the software path has VLC
    // blend them into its frames), in the subtitles' font (Settings → Subtitles).
    FontedSubtitleView *subs_ = nullptr;
    FontedSubtitleView *subs2_ = nullptr;  // the second subtitle
    std::string subs_font_;  // the text face attached to the libass track (subtitle_font_for); empty: Pylon Default
    std::vector<TextCue> second_;
    std::vector<std::shared_ptr<const wnk::media::SubtitleCue>> second_cues_;  // second_'s, for subs2_
    std::string second_name_, second_for_;  // the file's name; the video it is for
    std::string added_audio_, added_audio_name_, added_audio_for_;  // offer_audio_files: path, name, video
    int teletext_ = 0;          // the teletext page shown (0: none)
    int teletext_pending_ = 0;  // a page to show once this file (reopened) plays
    void teletext_go(wnk::ui::Ui &ui, int page);  // a page (wraps within 100-899) or a link key
    void teletext_menu(wnk::ui::Ui &ui);
    bool teletext_key(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e);  // while pages show
    // The files of one kind (Subtitle or Audio) in the playing file's folder, as (name, path), to
    // `show` (on a share: listed on a worker; dropped when another file opens meanwhile).
    using FilesShow = std::function<void(wnk::ui::Ui &, std::vector<std::pair<std::string, std::string>>)>;
    void files_beside(wnk::ui::Ui &ui, wnk::platform::FileKind kind, FilesShow show);
    int subs_track_ = -2;          // the track styled ASS was looked at for
    bool subs_ass_done_ = false;   // its header was found and given to libass (or it has none)
    float subs_retry_s_ = 0;
    std::pair<int, int> subs_size_{0, 0};
    View *catcher_ = nullptr;   // takes focus while the controls are hidden (no visible ring); disabled otherwise
    wnk::Point pointer_at_{};   // where the pointer last moved to (update(): a move shows the controls)
    View *overlay_ = nullptr;
    wnk::ui::Column *bar_ = nullptr;  // the floating control bar
    View *titles_box_ = nullptr;  // the title line's background
    View *top_row_ = nullptr;     // the title and the format chip
    int bar_opacity_ = 100, bar_margin_ = 0;
    int bar_hide_s_ = 4;          // idle seconds before the bar hides (set_bar_hide_s)
    bool skip_buttons_ = false;   // the −10 s / +10 s buttons show (set_skip_buttons)
    int bar_percent_ = 100;       // its size (set_bar_percent)
    int play_colour_ = 1;         // the play button's colour (set_play_colour)
    int panel_tabs_ = 0;          // the panel's tabs mode (set_panel_tabs)
    bool double_back_ = true;     // closing takes a second Back (set_double_back)
    std::vector<ui::IconButton *> round_btns_;  // the bar's round buttons, sized with it
    View *back10_btn_ = nullptr, *fwd10_btn_ = nullptr;
    bool bar_dirty_ = false;      // changed since stored
    SubtitleLook look_;
    bool look_dirty_ = false;     // changed since stored
    bool bar_preview_ = false;    // the bar shows behind the open panel (set_bar_preview)
    ClockView *clock_view_ = nullptr;
    wnk::ui::View *teletext_box_ = nullptr;  // the teletext page number, top left, while pages show
    wnk::ui::Label *teletext_label_ = nullptr;
    ClockLook clock_;
    bool clock_dirty_ = false;    // changed since stored
    PlayerPanel *panel_ = nullptr;
    View *panel_opener_ = nullptr;  // focus returns here when the panel closes
    wnk::ui::Label *title_ = nullptr, *subtitle_ = nullptr;
    wnk::ui::Label *time_ = nullptr, *length_ = nullptr, *format_ = nullptr;
    wnk::ui::Label *chapter_ = nullptr, *ends_ = nullptr;
    wnk::ui::Label *button_hint_ = nullptr;  // the focused control's name, in the bar's top row
    View *buttons_ = nullptr;
    wnk::ui::Spinner *spinner_ = nullptr;
    SeekBar *seek_ = nullptr;
    PlayPauseButton *play_ = nullptr;
    PillButton *speed_btn_ = nullptr;
    View *prev_btn_ = nullptr, *next_btn_ = nullptr;
    float idle_s_ = 0;
    float overlay_alpha_ = 1, overlay_target_ = 1;
    float clock_s_ = 0;
    float speed_settle_s_ = 0;
    float effects_wait_s_ = 0;  // > 0: audio effects to reopen with once it runs out
    float encoding_wait_s_ = 0;  // > 0: a subtitle encoding to reopen with once it runs out
    float history_s_ = 0;       // since the position was last remembered
    bool ended_ = false;        // this file played to its end
    bool resume_note_ = false;  // start_at_ms_ is a resume point: say so when it applies  // after a speed change, before checking what the engine plays
    bool controls_ = true;
    bool audio_file_ = false;   // a local audio file: its cover shows (unless a visualisation does)
    bool in_menu_ = false;      // a disc menu shows: arrows and OK go to it while the controls are hidden
    float menu_check_s_ = 0;
    bool menu_skipped_ = false;  // disc menus off (Settings): the main film was started once
    bool closing_ = false;
    double back_at_ = -1;      // a first Back that would have closed the player (Ui ms); -1: none
    bool applied_ = false;     // apply_session ran for this file
    bool background_ = false;  // kept by the app while the viewer browses (music)
    // The same file opened again (new audio effects): what the viewer had chosen, restored once the
    // tracks exist.
    struct Reopen {
        int audio_track = -1, subtitle_track = -1;
        int audio_delay_ms = 0, subtitle_delay_ms = 0;
    };
    std::optional<Reopen> reopen_;
    uint64_t opened_ = 0;               // counts start(): a sidecar search applies to its own file only
    wnk::async::Lifetime lifetime_;     // the sidecar search's result is dropped once the screen is gone
    bool software_ = false;    // this file fell back to the software path
    bool reported_ = false;
    int pending_panel_ = -1;
    int64_t start_at_ms_ = -1;
    LeaveHook on_leave_;
    bool pip_ = false;  // the picture is in the box now
    PipHook on_pip_;    // enable_pip
    int pip_corner_ = 3, pip_size_ = 2;  // AppSettings pip_corner, pip_size
    bool pip_dirty_ = false;             // changed since stored
    ui::IconButton *pip_btn_ = nullptr;       // the control bar's: Services::enter_pip
    wnk::ui::ImageView *pip_full_ = nullptr;  // in the box's top left corner while the pointer moves there
    wnk::ui::ImageView *pip_close_ = nullptr; // in its top right one, as long
    wnk::ui::ImageView *pip_play_ = nullptr;  // in its middle, as long, while paused
    float pip_buttons_s_ = 0;              // how long they stay
    bool pip_paused_ = false;              // pip_media_change paused the box
    bool pip_taken_ = false;               // another app has the TV's sound or picture, not given back yet
    std::string leave_notice_;  // after an error, for the TV's notification (with on_leave_)
    ui::SplashCover *leave_cover_ = nullptr;  // shown when left with on_leave_, until the app quits
};

}  // namespace vplayer
