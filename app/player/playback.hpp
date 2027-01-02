// SPDX-License-Identifier: GPL-3.0-or-later
//
// Playback seen from the player screen: a state, a clock, a few controls, and decoded video frames.
//
// Two implementations:
//   * VLC (software path, P1): libVLC decodes; frames arrive in I420 through libvlc's video callbacks
//     and are drawn by VideoView with a YUV shader; audio goes to PulseAudio by libVLC itself.
//   * Demo: a test pattern and a fake clock, for host builds without libVLC (UI work, screenshots).
//   * Hardware (hw_playback.hpp): the TV decodes onto its video plane; subtitles come back as cues
//     the screen draws (subtitle_cues), since VLC neither decodes nor blends them there.
//
// Threading: every method is called on the main thread. FrameSink is the one object shared with a
// decoder thread.
#pragma once

#include "subtitle_look.hpp"

#include "wnk/media/media.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct libvlc_instance_t;

namespace vplayer {

// Decoded I420 frames handed from a decoder thread to the main thread, three buffers deep: the writer
// fills one, one is the newest finished frame, the main thread reads the third. Nobody waits: the
// writer overwrites an unread finished frame, the reader keeps the last one until a newer exists.
class FrameSink {
 public:
    struct Format {
        int width = 0, height = 0;       // visible picture
        int pitch[3] = {0, 0, 0};        // bytes per row of Y, U, V
        int lines[3] = {0, 0, 0};        // rows allocated per plane
        int sar_num = 1, sar_den = 1;    // sample aspect ratio (non-square pixels)
        bool full_range = false;         // J420 (0-255) rather than I420 (16-235)
        // The part of width×height that is picture: libVLC's video callbacks are given the coded size
        // (1280×738 for a 1280×720 H.264 stream), so the visible size comes from the track (0: all).
        int visible_width = 0, visible_height = 0;
    };

    // Decoder side ------------------------------------------------------------------------------------
    // (Re)allocates the buffers for a picture size; fills fmt's pitches and lines.
    void configure(Format &fmt);
    // A buffer to decode into (its three plane pointers). Never the one the main thread reads.
    int begin_write(uint8_t *planes[3]);
    void end_write(int buffer);  // the frame is complete and the newest
    void set_sar(int num, int den);
    void set_visible_size(int width, int height);

    // Main thread -------------------------------------------------------------------------------------
    // The newest finished frame if it is newer than the last one taken; it stays valid (unchanged)
    // until the next call. False if there is nothing new.
    bool take(Format *fmt, const uint8_t *planes[3], uint64_t *serial);
    Format format() const;
    // Bumps with every finished frame: lets the main thread redraw only when there is a new one.
    uint64_t serial() const;

 private:
    mutable std::mutex mu_;
    Format fmt_;
    std::vector<uint8_t> buf_[3];
    size_t plane_offset_[3] = {0, 0, 0};
    int writing_ = -1, ready_ = -1, reading_ = -1;
    uint64_t serial_ = 0;       // bumps with every finished frame
    uint64_t generation_ = 0;   // bumps with every configure
};

enum class PlayState : uint8_t { Opening, Playing, Paused, Ended, Error };

// A selectable track as libVLC names it ("Track 1 - [English]"). id -1 is "off" where that exists.
struct TrackOption {
    int id = -1;
    std::string name;
};

struct Chapter {
    std::string name;
    int64_t start_ms = 0;
};

// A title of a disc (DVD, Blu-ray): the film, extras, menus.
struct Title {
    std::string name;
    int64_t length_ms = 0;
    bool menu = false;
};

// Audio effects (VLC's audio filters). Neutral: no equalizer, 100 %, nothing else.
struct AudioEffects {
    // VLC 3's 18 presets come first; the viewer's own bands after them.
    static constexpr int kCustomEqualizer = 18;
    int equalizer = -1;      // preset index (libVLC's order: flat, classical, club, ...), kCustomEqualizer, -1 off
    std::array<float, 11> bands{};  // kCustomEqualizer: preamp, then 60 Hz ... 16 kHz, in dB (-20..20)
    int volume = 100;        // percent, up to 200
    bool normalize = false;  // VLC's normvol: steadier loudness
    bool widen = false;      // VLC's stereo_widen
    bool compressor = false;   // VLC's compressor: loud and quiet parts closer
    bool spatializer = false;  // VLC's spatializer: room sound
    int pitch = 0;             // semitones, -12..12 (VLC's scaletempo_pitch)
    int visual = 0;            // files without video: index into visual_effect_names(), 0 off
    // Stereo mode (StereoMode): VLC's mono filter (both sides mixed, or one side on both) or its
    // remap filter (sides swapped); their settings are the player's variables (set_stereo_options).
    enum StereoMode : int { Stereo, Mono, LeftOnly, RightOnly, Reversed };
    int stereo = Stereo;
    bool active() const { return equalizer >= 0 || volume != 100 || !filter_chain().empty(); }
    // The filters these settings need besides the equalizer and the volume, ':' between them, in
    // VLC's names; set when the audio starts (a change reopens).
    std::string filter_chain() const {
        std::string out;
        auto add = [&out](const char *f) { out += (out.empty() ? "" : ":") + std::string(f); };
        if (stereo == Mono || stereo == LeftOnly || stereo == RightOnly) add("mono");
        if (stereo == Reversed) add("remap");
        if (normalize) add("normvol");
        if (widen) add("stereo_widen");
        if (compressor) add("compressor");
        if (spatializer) add("spatializer");
        if (pitch != 0) add("scaletempo_pitch");
        return out;
    }
    bool same_equalizer(const AudioEffects &o) const {
        return equalizer == o.equalizer && (equalizer != kCustomEqualizer || bands == o.bands);
    }
    bool operator==(const AudioEffects &o) const {
        return same_equalizer(o) && volume == o.volume && normalize == o.normalize && widen == o.widen &&
               compressor == o.compressor && spatializer == o.spatializer && pitch == o.pitch && visual == o.visual &&
               stereo == o.stereo;
    }
    bool operator!=(const AudioEffects &o) const { return !(*this == o); }
};
// VLC's visualisations (the "visual" module's effects) for files without video: names for people,
// and the effect each one is, by index ("" for Off).
const std::vector<std::string> &visual_effect_names();
const char *visual_effect(int index);
// People's names for VLC's equalizer presets, in libVLC's order.
std::vector<std::string> equalizer_preset_labels();

// Picture adjustments (VLC's "adjust" filter). Neutral values: 1, 1, 1, 1, 0.
struct PictureAdjust {
    bool enabled = false;
    float brightness = 1, contrast = 1, saturation = 1, gamma = 1, hue = 0;
};

// Everything the player's panel can change. Implementations ignore what they cannot do; the
// defaults below are "not supported" (empty lists, no-ops).
class Playback {
 public:
    virtual ~Playback() = default;
    virtual PlayState state() const = 0;
    virtual int64_t time_ms() const = 0;
    virtual int64_t length_ms() const = 0;  // 0 while unknown
    virtual bool seekable() const = 0;
    virtual void set_pause(bool pause) = 0;
    virtual void seek_ms(int64_t position) = 0;  // absolute, clamped
    virtual std::shared_ptr<FrameSink> frames() const = 0;
    // What is playing, for the format chip ("H.264 1280×720 · software"); empty until known.
    virtual std::string describe() const = 0;
    virtual std::string error() const = 0;
    // Called every frame on the main thread: lets an implementation poll its engine.
    virtual void tick() {}
    // The TV draws the picture on its video plane under the UI (hardware path): the screen must
    // be cleared to transparent and frames() is unused.
    virtual bool video_plane() const { return false; }
    // Failed before showing anything in a way another engine may not (the TV decoder refused the
    // stream): the player should try the software path.
    virtual bool can_fall_back() const { return false; }

    // ---- tracks ----
    virtual std::vector<TrackOption> audio_tracks() const { return {}; }
    virtual int audio_track() const { return -1; }
    virtual void set_audio_track(int) {}
    virtual std::vector<TrackOption> subtitle_tracks() const { return {}; }  // includes "off" (-1)
    virtual int subtitle_track() const { return -1; }
    virtual void set_subtitle_track(int) {}
    virtual bool add_subtitle_file(const std::string &) { return false; }
    // An audio file played along with this one (another language, a commentary): one more audio
    // track, selected. Only the software path (VLC's own audio output) takes one.
    virtual bool add_audio_file(const std::string &) { return false; }
    // Teletext pages (VLC's zvbi decoder draws them over the picture: the software path only).
    // Whether the file has teletext; whether this engine shows its pages; the page shown (0: none).
    // set_teletext_page: a page 100-899, a TeletextKey (the page's coloured links, its index), or 0 to
    // close it (the subtitle track chosen before comes back).
    enum TeletextKey : int { TeletextRed = 'r' << 16, TeletextGreen = 'g' << 16, TeletextYellow = 'y' << 16,
                             TeletextBlue = 'b' << 16, TeletextIndex = 'i' << 16 };
    virtual bool has_teletext() const { return false; }
    virtual bool shows_teletext_pages() const { return false; }
    virtual int teletext_page() const { return 0; }
    virtual void set_teletext_page(int) {}
    virtual std::vector<TrackOption> video_tracks() const { return {}; }
    virtual int video_track() const { return -1; }
    virtual void set_video_track(int) {}

    // ---- subtitles the screen draws (hardware path) ----
    // The cues of the selected subtitle track showing now, with the subtitle delay applied. Empty
    // when the engine draws subtitles into its own frames (software path) or none are showing.
    virtual std::vector<std::shared_ptr<const wnk::media::SubtitleCue>> subtitle_cues() const { return {}; }
    // ASS/SSA: the selected track's script header (empty: plain text) and the picture's size, which
    // the script's coordinates are scaled from.
    virtual std::string subtitle_ass_header() const { return {}; }
    // Fonts the media carries for its styled subtitles (Matroska attachments).
    virtual std::vector<wnk::media::FontAttachment> subtitle_fonts() const { return {}; }
    virtual std::pair<int, int> video_size() const { return {0, 0}; }
    // How text subtitles should look (Settings): height as a fraction of the picture, on a box.
    // Aspect mode and zoom for engines whose picture the screen does not draw (the TV decoder):
    // the picture's rectangle on screen. False when the engine draws through VideoView instead.
    // `mode` is an AspectMode (video_view.hpp) as an int; `crop` a ratio (crop_ratio), 0 for none.
    virtual bool set_picture_area(int mode, float zoom, float crop) {
        (void)mode;
        (void)zoom;
        (void)crop;
        return false;
    }
    // The box that picture is fitted into, in the 1920x1080 app space: the whole screen by default, a
    // smaller one for picture in picture (pip.hpp). Engines that draw through VideoView ignore it (the
    // screen places the view).
    virtual void set_picture_box(const wnk::Rect &box) { (void)box; }
    // How text subtitles look (the panel's Player tab), at once. True when subtitle_ass_header()
    // changed with it (the app draws the subtitles: its libass track is made again); the software
    // path applies it in VLC (a new line shows it; position and distance at once).
    virtual bool set_subtitle_look(const SubtitleLook &look) {
        (void)look;
        return false;
    }
    // The subtitles' font (Settings → Subtitle font, font_catalog.hpp subtitle_font_for): `file` the text
    // face, `ass_name` its full name, both empty for Pylon Default. True when subtitle_ass_header()
    // changed with it (the app attaches the face to its libass track, made again); the software path
    // gives the file to VLC's text renderer (a new line shows it).
    virtual bool set_subtitle_font(const std::string &file, const std::string &ass_name) {
        (void)file;
        (void)ass_name;
        return false;
    }
    // The room the player's controls take at the subtitles' edge while they show, a fraction of the
    // height (0 when hidden): text subtitles in the viewer's look keep at least that far from it.
    // True when subtitle_ass_header() changes with it (styled ASS keeps its own margins).
    virtual bool set_subtitle_lift(float fraction) {
        (void)fraction;
        return false;
    }

    // ---- timing ----
    virtual void set_audio_delay_ms(int64_t) {}
    virtual void set_subtitle_delay_ms(int64_t) {}
    virtual float rate() const { return 1; }
    // False where set_rate does nothing (the TV decoder path, until its audio can be stretched).
    virtual bool can_change_rate() const { return true; }
    virtual void set_rate(float) {}
    // Frame by frame: pauses, then shows the next frame (the software path: the TV decoder cannot).
    virtual bool can_step_frame() const { return false; }
    virtual void step_frame() {}
    virtual std::vector<Chapter> chapters() const { return {}; }
    // Discs: their titles (empty for files with only one), the current one, switching.
    virtual std::vector<Title> titles() const { return {}; }
    virtual int title() const { return -1; }
    virtual void set_title(int) {}
    virtual int chapter() const { return -1; }
    virtual void set_chapter(int) {}
    // A disc's menu is showing: its buttons take the remote's arrows and OK (navigate).
    virtual bool in_menu() const { return false; }
    enum class MenuKey : uint8_t { Up, Down, Left, Right, Activate };
    virtual void navigate(MenuKey) {}

    // ---- audio ----
    virtual std::vector<std::string> equalizer_presets() const { return {}; }
    virtual void set_equalizer(int /*preset, -1 off*/) {}
    virtual void set_volume_percent(int) {}  // 100 = unchanged, up to 200
    // Applies `fx` to what plays now if the engine can without reopening; false when the file must be
    // opened again with them (the TV decoder path: VLC filters the audio before the TV gets it).
    virtual bool apply_audio_effects(const AudioEffects &fx) {
        (void)fx;
        return true;
    }

    // ---- video ----
    // VLC's deinterlace modes ("yadif", "bob", ...); empty turns deinterlacing off.
    virtual bool can_filter_video() const { return false; }
    virtual void set_deinterlace(const std::string &) {}
    virtual void set_picture_adjust(const PictureAdjust &) {}
    // A PNG of the picture showing now (the software path: the TV decoder's picture is out of
    // reach). False when the engine cannot or the write failed.
    virtual bool can_snapshot() const { return false; }
    virtual bool snapshot(const std::string &png_path) {
        (void)png_path;
        return false;
    }

    // ---- information ----
    // Label/value pairs for the Info tab ("Video", "H.264 1920×1080 · 23.976 fps").
    virtual std::vector<std::pair<std::string, std::string>> info() const { return {}; }
};

// libVLC software playback of a local path or URL; nullptr if libVLC is not in this build.
// `options` are per-media libVLC options (":no-audio", ":avcodec-threads=4"), for experiments.
// `effects`: all set before play; equalizer and volume then change live (the equalizer by reopening
// while normalise or widen is on). `subtitle_font`: the file VLC draws text subtitles in (font_catalog.hpp
// subtitle_font_for); empty: the engine's (Inter SemiBold).
std::unique_ptr<Playback> open_vlc_playback(libvlc_instance_t *vlc, const std::string &mrl,
                                            const std::vector<std::string> &options = {}, const AudioEffects &effects = {},
                                            const std::string &subtitle_font = {});
// A test pattern with a two-hour fake clock.
std::unique_ptr<Playback> open_demo_playback();

}  // namespace vplayer
