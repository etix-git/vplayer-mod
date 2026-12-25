// SPDX-License-Identifier: GPL-3.0-or-later
//
// Demo playback for host builds: SMPTE-like colour bars in I420 and a fake two-hour clock, so the
// player screen can be developed and screenshotted without libVLC.
#include "player/playback.hpp"
#include "tr.hpp"

#include <chrono>
#include <utility>

namespace vplayer {

namespace {

using Clock = std::chrono::steady_clock;

class DemoPlayback final : public Playback {
 public:
    DemoPlayback() : sink_(std::make_shared<FrameSink>()), start_(Clock::now()) {
        FrameSink::Format f;
        f.width = 1280;
        f.height = 720;
        sink_->configure(f);
        // Bars: white, yellow, cyan, green, magenta, red, blue (BT.709 limited-range YUV).
        static const uint8_t bars[7][3] = {{235, 128, 128}, {219, 16, 138}, {188, 154, 16}, {173, 42, 26},
                                           {78, 214, 230},  {63, 102, 240}, {32, 240, 118}};
        uint8_t *p[3];
        const int b = sink_->begin_write(p);
        for (int y = 0; y < f.height; ++y)
            for (int x = 0; x < f.width; ++x) p[0][y * f.pitch[0] + x] = bars[x * 7 / f.width][0];
        for (int y = 0; y < f.height / 2; ++y)
            for (int x = 0; x < f.width / 2; ++x) {
                const auto &c = bars[x * 2 * 7 / f.width];
                p[1][y * f.pitch[1] + x] = c[1];
                p[2][y * f.pitch[2] + x] = c[2];
            }
        sink_->end_write(b);
    }

    PlayState state() const override { return paused_ ? PlayState::Paused : PlayState::Playing; }
    int64_t time_ms() const override {
        const int64_t t = paused_ ? paused_at_
                                  : offset_ + std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start_).count();
        return t < kLength ? t : kLength;
    }
    int64_t length_ms() const override { return kLength; }
    bool seekable() const override { return true; }
    void set_pause(bool pause) override {
        if (pause == paused_) return;
        if (pause) {
            paused_at_ = time_ms();
        } else {
            offset_ = paused_at_;
            start_ = Clock::now();
        }
        paused_ = pause;
    }
    void seek_ms(int64_t position) override {
        position = position < 0 ? 0 : (position > kLength ? kLength : position);
        offset_ = paused_at_ = position;
        start_ = Clock::now();
    }
    std::shared_ptr<FrameSink> frames() const override { return sink_; }
    std::string describe() const override { return "Test pattern 1280×720 · demo"; }
    std::string error() const override { return {}; }

    // Fake tracks and chapters, so the player's panel can be built and screenshotted on a desktop.
    std::vector<TrackOption> audio_tracks() const override {
        std::vector<TrackOption> v{{1, "English · E-AC-3 5.1"}, {2, "Commentary · AAC stereo"}};
        for (size_t k = 0; k < added_audio_.size(); ++k) v.push_back({10 + static_cast<int>(k), added_audio_[k]});
        return v;
    }
    bool has_teletext() const override { return true; }
    bool shows_teletext_pages() const override { return true; }
    int teletext_page() const override { return teletext_; }
    void set_teletext_page(int page) override {
        if (page < 1000) teletext_ = page;
    }
    bool add_audio_file(const std::string &path) override {
        added_audio_.push_back(path.substr(path.rfind('/') + 1));
        set_audio_track(9 + static_cast<int>(added_audio_.size()));
        return true;
    }
    // A track change lands a moment later, as with the TV decoder (it reloads on its own thread).
    int audio_track() const override { return audio_; }
    void set_audio_track(int id) override { want_audio_ = {id, Clock::now() + kSwitch}; }
    std::vector<TrackOption> subtitle_tracks() const override {
        return {{-1, tr("Off")}, {3, "English · SRT (file next to the video)"}, {4, "English SDH · PGS"}, {5, "Spanish · ASS"}};
    }
    int subtitle_track() const override { return spu_; }
    void set_subtitle_track(int id) override { want_spu_ = {id, Clock::now() + kSwitch}; }
    void tick() override {
        const auto now = Clock::now();
        for (auto [want, track] : {std::pair{&want_audio_, &audio_}, std::pair{&want_spu_, &spu_}}) {
            if (want->second != Clock::time_point{} && now >= want->second) {
                *track = want->first;
                want->second = {};
            }
        }
    }
    float rate() const override { return rate_; }
    void set_rate(float r) override { rate_ = r; }
    std::vector<Chapter> chapters() const override {
        return {{"Opening", 0}, {"The road north", 900000}, {"Base camp", 2400000}, {"Night market", 5000000},
                {"The summit", 6600000}, {"Credits", 7800000}};
    }
    int chapter() const override {
        int c = 0;
        const auto ch = chapters();
        for (size_t i = 0; i < ch.size(); ++i)
            if (time_ms() >= ch[i].start_ms) c = static_cast<int>(i);
        return c;
    }
    void set_chapter(int c) override {
        const auto ch = chapters();
        if (c >= 0 && c < static_cast<int>(ch.size())) seek_ms(ch[static_cast<size_t>(c)].start_ms);
    }
    std::vector<std::string> equalizer_presets() const override {
        return equalizer_preset_labels();
    }
    bool can_filter_video() const override { return true; }
    std::vector<std::pair<std::string, std::string>> info() const override {
        return {{tr("Video"), "Test pattern 1280×720 · 30 fps"},
                {tr("Audio {number}", {{"number", "1"}}), "E-AC-3 · 6 ch · 48000 Hz · English"},
                {tr("Audio {number}", {{"number", "2"}}), "AAC · 2 ch · 48000 Hz · English"},
                {tr("Subtitles {number}", {{"number", "1"}}), "SubRip · English"},
                {tr("Frames"), tr("{shown} shown · {dropped} dropped", {{"shown", "2512"}, {"dropped", "0"}})},
                {tr("Decoding"), "Demo engine (host build)"}};
    }

 private:
    int audio_ = 1, spu_ = 3;
    std::vector<std::string> added_audio_;
    int teletext_ = 0;
    static constexpr std::chrono::milliseconds kSwitch{1200};
    std::pair<int, Clock::time_point> want_audio_{}, want_spu_{};  // time {}: none
    float rate_ = 1;
    static constexpr int64_t kLength = 2 * 3600 * 1000 + 14 * 60 * 1000 + 5 * 1000;
    std::shared_ptr<FrameSink> sink_;
    Clock::time_point start_;
    int64_t offset_ = 5021 * 1000, paused_at_ = 0;
    bool paused_ = false;
};

}  // namespace

std::unique_ptr<Playback> open_demo_playback() { return std::make_unique<DemoPlayback>(); }

}  // namespace vplayer
