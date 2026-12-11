// SPDX-License-Identifier: GPL-3.0-or-later
#include "vlc_still.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <thread>

#if VPLAYER_HAVE_LIBVLC
#include <vlc/vlc.h>
#include <vlc_common.h>
#include <vlc_interrupt.h>
#include <vlc_stream.h>
#endif

namespace vplayer {

#if VPLAYER_HAVE_LIBVLC

VlcCancel::VlcCancel() : ctx_(vlc_interrupt_create()) {}

VlcCancel::~VlcCancel() {
    if (ctx_ != nullptr) vlc_interrupt_destroy(static_cast<vlc_interrupt_t *>(ctx_));
}

void VlcCancel::cancel() {
    cancelled_ = true;
    if (ctx_ != nullptr) vlc_interrupt_kill(static_cast<vlc_interrupt_t *>(ctx_));
}

namespace {

struct Grab {
    std::mutex mu;
    std::condition_variable cv;
    std::vector<uint8_t> *pixels = nullptr;
    int shown = 0;
};

void *grab_lock(void *opaque, void **planes) {
    planes[0] = static_cast<Grab *>(opaque)->pixels->data();
    return nullptr;
}
void grab_unlock(void *, void *, void *const *) {}
void grab_display(void *opaque, void *) {
    auto *g = static_cast<Grab *>(opaque);
    std::lock_guard<std::mutex> lock(g->mu);
    ++g->shown;
    g->cv.notify_all();
}

// While it lives, reads on this thread give up when `cancel` is cancelled.
class InterruptScope {
 public:
    explicit InterruptScope(VlcCancel &cancel)
        : old_(vlc_interrupt_set(static_cast<vlc_interrupt_t *>(cancel.interrupt_context()))) {}
    ~InterruptScope() { vlc_interrupt_set(old_); }
    InterruptScope(const InterruptScope &) = delete;
    InterruptScope &operator=(const InterruptScope &) = delete;

 private:
    vlc_interrupt_t *old_;
};

}  // namespace

bool vlc_first_picture(libvlc_media_t *m, int width, int height, int timeout_ms, const std::function<bool()> &stop,
                       std::vector<uint8_t> *bgra) {
    bgra->assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    libvlc_media_player_t *mp = libvlc_media_player_new_from_media(m);
    libvlc_media_release(m);
    if (mp == nullptr) return false;
    Grab g;
    g.pixels = bgra;
    libvlc_video_set_callbacks(mp, &grab_lock, &grab_unlock, &grab_display, &g);
    libvlc_video_set_format(mp, "RV32", static_cast<unsigned>(width), static_cast<unsigned>(height),
                            static_cast<unsigned>(width * 4));
    bool got = false;
    if (libvlc_media_player_play(mp) == 0) {
        std::unique_lock<std::mutex> lock(g.mu);
        // In steps, so that quitting the app or leaving the picture does not wait for it.
        for (int waited = 0; waited < timeout_ms && !got && !stop(); waited += 100)
            got = g.cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return g.shown >= 1; });
    }
    libvlc_media_player_stop(mp);
    libvlc_media_player_release(mp);
    return got;
}

FetchResult vlc_fetch(libvlc_instance_t *vlc, const std::string &mrl, size_t max_bytes, std::string *out,
                      std::string *error, VlcCancel &cancel) {
    out->clear();
    if (vlc == nullptr) {
        *error = "no libVLC";
        return FetchResult::Failed;
    }
    // A stream needs a VLC object for a parent: a player that never plays (as player/vlc_vars.cpp
    // uses one). Sign-ins and certificate questions go through the instance's dialogs as for playback.
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc);
    if (mp == nullptr) {
        *error = "no player";
        return FetchResult::Failed;
    }
    FetchResult result = FetchResult::Ok;
    {
        InterruptScope interrupt(cancel);
        stream_t *s = vlc_stream_NewURL(reinterpret_cast<vlc_object_t *>(mp), mrl.c_str());
        if (s == nullptr) {
            result = cancel.cancelled() ? FetchResult::Cancelled : FetchResult::Failed;
            *error = "cannot be opened";
        } else {
            uint64_t size = 0;
            if (vlc_stream_GetSize(s, &size) == VLC_SUCCESS && size > max_bytes) {
                result = FetchResult::TooLarge;
            } else {
                out->reserve(size > 0 ? static_cast<size_t>(size) : size_t{1} << 20);
                std::vector<char> buf(64u << 10);
                for (;;) {
                    if (cancel.cancelled()) {
                        result = FetchResult::Cancelled;
                        break;
                    }
                    const ssize_t n = vlc_stream_Read(s, buf.data(), buf.size());
                    if (n <= 0) break;
                    if (out->size() + static_cast<size_t>(n) > max_bytes) {
                        result = FetchResult::TooLarge;
                        break;
                    }
                    out->append(buf.data(), static_cast<size_t>(n));
                }
                if (result == FetchResult::Ok && (out->empty() || (size > 0 && out->size() < size))) {
                    result = cancel.cancelled() ? FetchResult::Cancelled : FetchResult::Failed;
                    *error = "read " + std::to_string(out->size()) + " of " + std::to_string(size) + " bytes";
                }
            }
            vlc_stream_Delete(s);
        }
    }
    libvlc_media_player_release(mp);
    if (result != FetchResult::Ok) out->clear();
    if (result == FetchResult::TooLarge) *error = "larger than " + std::to_string(max_bytes >> 20) + " MiB";
    return result;
}

bool vlc_grab_still(libvlc_instance_t *vlc, const std::string &mrl, int max_w, int max_h, wnk::image::ImageRGBA *out,
                    int *src_w, int *src_h, std::string *error, VlcCancel &cancel) {
    if (vlc == nullptr) {
        *error = "no libVLC";
        return false;
    }
    const bool remote = mrl.find("://") != std::string::npos;
    libvlc_media_t *m = remote ? libvlc_media_new_location(vlc, mrl.c_str()) : libvlc_media_new_path(vlc, mrl.c_str());
    if (m == nullptr) {
        *error = "cannot be opened";
        return false;
    }
    // The picture's size first, for the size VLC scales it to.
    libvlc_media_parse_with_options(m, remote ? libvlc_media_parse_network : libvlc_media_parse_local, 8000);
    for (int i = 0; i < 900 && libvlc_media_get_parsed_status(m) == 0 && !cancel.cancelled(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    int vw = 0, vh = 0;
    libvlc_media_track_t **tracks = nullptr;
    const unsigned n = libvlc_media_tracks_get(m, &tracks);
    for (unsigned i = 0; i < n; ++i)
        if (tracks[i]->i_type == libvlc_track_video && tracks[i]->video && vw == 0) {
            vw = static_cast<int>(tracks[i]->video->i_width);
            vh = static_cast<int>(tracks[i]->video->i_height);
        }
    if (n > 0) libvlc_media_tracks_release(tracks, n);
    if (vw <= 0 || vh <= 0 || cancel.cancelled()) {
        libvlc_media_release(m);
        *error = cancel.cancelled() ? "cancelled" : "no picture in it";
        return false;
    }
    if (static_cast<uint64_t>(vw) * static_cast<uint64_t>(vh) > 400'000'000ull) {  // VLC decodes it whole
        libvlc_media_release(m);
        *error = "too large";
        return false;
    }
    int w = 0, h = 0;
    wnk::image::fit_size(vw, vh, max_w, max_h, &w, &h);
    for (const char *o : {":no-audio", ":no-spu", ":no-sub-autodetect-file", ":avcodec-hw=none", ":no-video-title-show"})
        libvlc_media_add_option(m, o);
    std::vector<uint8_t> bgra;
    if (!vlc_first_picture(m, w, h, 15000, [&cancel] { return cancel.cancelled(); }, &bgra)) {
        *error = cancel.cancelled() ? "cancelled" : "no picture from libVLC";
        return false;
    }
    out->width = w;
    out->height = h;
    out->pixels.resize(bgra.size());
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {  // BGRX → RGBA, opaque
        out->pixels[i] = bgra[i + 2];
        out->pixels[i + 1] = bgra[i + 1];
        out->pixels[i + 2] = bgra[i];
        out->pixels[i + 3] = 255;
    }
    *src_w = vw;
    *src_h = vh;
    return true;
}

#else

VlcCancel::VlcCancel() = default;
VlcCancel::~VlcCancel() = default;
void VlcCancel::cancel() { cancelled_ = true; }

bool vlc_first_picture(libvlc_media_t *, int, int, int, const std::function<bool()> &, std::vector<uint8_t> *) {
    return false;
}

FetchResult vlc_fetch(libvlc_instance_t *, const std::string &, size_t, std::string *out, std::string *error, VlcCancel &) {
    out->clear();
    *error = "no libVLC";
    return FetchResult::Failed;
}

bool vlc_grab_still(libvlc_instance_t *, const std::string &, int, int, wnk::image::ImageRGBA *, int *, int *,
                    std::string *error, VlcCancel &) {
    *error = "no libVLC";
    return false;
}

#endif

}  // namespace vplayer
