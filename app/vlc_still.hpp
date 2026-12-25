// SPDX-License-Identifier: GPL-3.0-or-later
//
// libVLC for pictures: reading a file from a share as playback reads it (vlc_stream through VLC's
// access modules, with the sign-ins VLC keeps and asks for), and decoding the formats only VLC knows
// (its first picture, through the video callbacks). VLC 3 does not turn a picture by its EXIF
// orientation on this path, so a JPEG from a share is read as bytes, not decoded here.
//
// Builds without libVLC (the host) do neither: they fail with "no libVLC".
#pragma once

#include "wnk/image/image.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct libvlc_instance_t;
struct libvlc_media_t;

namespace vplayer {

// Stops a read or a decode in progress from another thread (VLC's interrupt context for reads). One
// per job: once cancelled it stays so.
class VlcCancel {
 public:
    VlcCancel();
    ~VlcCancel();
    VlcCancel(const VlcCancel &) = delete;
    VlcCancel &operator=(const VlcCancel &) = delete;
    void cancel();  // any thread
    bool cancelled() const { return cancelled_; }
    void *interrupt_context() const { return ctx_; }  // a vlc_interrupt_t *

 private:
    std::atomic<bool> cancelled_{false};
    void *ctx_ = nullptr;
};

enum class FetchResult { Ok, TooLarge, Failed, Cancelled };

// The whole file at `mrl` (smb://, ftp://, sftp://, nfs://, http(s)://...), at most `max_bytes`.
FetchResult vlc_fetch(libvlc_instance_t *vlc, const std::string &mrl, size_t max_bytes, std::string *out,
                      std::string *error, VlcCancel &cancel);

// The first picture of `mrl` (a path or an address) decoded by libVLC, fitted inside max_w × max_h
// (never enlarged), as RGBA; its own size in *src_w, *src_h.
bool vlc_grab_still(libvlc_instance_t *vlc, const std::string &mrl, int max_w, int max_h, wnk::image::ImageRGBA *out,
                    int *src_w, int *src_h, std::string *error, VlcCancel &cancel);

// The first picture `m` shows, scaled by VLC to width × height, as BGRA rows (VLC's RV32), waiting at
// most `timeout_ms` and giving up as soon as `stop` says so. Consumes `m`. Thumbnails use it too.
bool vlc_first_picture(libvlc_media_t *m, int width, int height, int timeout_ms, const std::function<bool()> &stop,
                       std::vector<uint8_t> *bgra);

}  // namespace vplayer
