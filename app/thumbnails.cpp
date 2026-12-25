// SPDX-License-Identifier: GPL-3.0-or-later
#include "thumbnails.hpp"

#include "vlc_still.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#if VPLAYER_HAVE_LIBVLC
#include <vlc/vlc.h>
#endif

namespace vplayer {

namespace {

constexpr const char *kCat = "thumbs";
constexpr int kWidth = 320;

void put16(std::string &s, uint32_t v) {
    s += static_cast<char>(v & 0xFF);
    s += static_cast<char>(v >> 8 & 0xFF);
}
void put32(std::string &s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
}

}  // namespace

std::string thumbnail_name(const std::string &path, uint64_t size, int64_t modified_s) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a over path, size and date
    auto mix = [&h](const void *p, size_t n) {
        const auto *b = static_cast<const uint8_t *>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(path.data(), path.size());
    mix(&size, sizeof size);
    mix(&modified_s, sizeof modified_s);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%016llx.bmp", static_cast<unsigned long long>(h));
    return buf;
}

std::string bmp_from_bgra(const uint8_t *px, int w, int h) {
    std::string s;
    const uint32_t image = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 4;
    s += "BM";
    put32(s, 54 + image);
    put32(s, 0);
    put32(s, 54);
    put32(s, 40);  // BITMAPINFOHEADER
    put32(s, static_cast<uint32_t>(w));
    put32(s, static_cast<uint32_t>(h));  // positive: bottom-up rows
    put16(s, 1);
    put16(s, 32);
    put32(s, 0);  // BI_RGB
    put32(s, image);
    put32(s, 2835);
    put32(s, 2835);
    put32(s, 0);
    put32(s, 0);
    for (int y = h - 1; y >= 0; --y) {
        const uint8_t *row = px + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            s += static_cast<char>(row[x * 4]);
            s += static_cast<char>(row[x * 4 + 1]);
            s += static_cast<char>(row[x * 4 + 2]);
            s += static_cast<char>(0xFF);  // opaque
        }
    }
    return s;
}

Thumbnails::Thumbnails(libvlc_instance_t *vlc, std::string cache_dir, CacheLimits limits, wnk::async::MainDispatcher &main)
    : vlc_(vlc), main_(main) {
    if (vlc_ == nullptr || cache_dir.empty()) return;
    cache_ = std::make_unique<BoundedFileCache>(std::move(cache_dir), "bmp", limits);
    if (!cache_->usable()) {
        cache_.reset();
        return;
    }
    WNK_LOGI(kCat, "cache %s: %zu files, %llu KiB (at most %zu, %llu KiB)", cache_->dir().c_str(), cache_->entries(),
             static_cast<unsigned long long>(cache_->bytes() >> 10), limits.max_entries,
             static_cast<unsigned long long>(limits.max_bytes >> 10));
    thread_ = std::thread([this] { run(); });
}

Thumbnails::~Thumbnails() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
    }
    quitting_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    alive_.reset();
}

std::string Thumbnails::get(const wnk::platform::FileEntry &e) {
    if (!cache_ || e.kind != wnk::platform::FileKind::Video || e.path.find("://") != std::string::npos) return {};
    const std::string name = thumbnail_name(e.path, e.size, e.modified_s);
    // Asked of the cache each time: a thumbnail it evicted since is made again.
    if (const std::string file = cache_->find(name); !file.empty()) return "file://" + file;
    std::lock_guard<std::mutex> lock(mu_);
    if (!failed_.count(e.path) && queued_.insert(e.path).second) {
        queue_.emplace_back(e.path, name);
        cv_.notify_all();
    }
    return {};
}

void Thumbnails::set_paused(bool paused) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        paused_ = paused;
    }
    cv_.notify_all();
}

void Thumbnails::run() {
    for (;;) {
        std::pair<std::string, std::string> job;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [this] { return stop_ || (!paused_ && !queue_.empty()); });
            if (stop_) return;
            job = std::move(queue_.front());
            queue_.pop_front();
        }
        const std::string bmp = make(job.first);
        auto stored = BoundedFileCache::PutResult::WriteFailed;
        if (!bmp.empty()) {
            stored = cache_->put(job.second, bmp);
            if (stored != BoundedFileCache::PutResult::Ok)
                WNK_LOGW(kCat, "%s not kept: %s (%zu files, %llu KiB)", job.first.c_str(),
                         BoundedFileCache::result_name(stored), cache_->entries(),
                         static_cast<unsigned long long>(cache_->bytes() >> 10));
        }
        std::lock_guard<std::mutex> lock(mu_);
        queued_.erase(job.first);
        if (stored != BoundedFileCache::PutResult::Ok) {
            failed_.insert(job.first);
            continue;
        }
        main_.post([this, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.lock()) return;
            ++generation_;
        });
    }
}

#if VPLAYER_HAVE_LIBVLC

std::string Thumbnails::make(const std::string &path) {
    const auto t0 = std::chrono::steady_clock::now();
    libvlc_media_t *m = libvlc_media_new_path(vlc_, path.c_str());
    if (m == nullptr) {
        WNK_LOGW(kCat, "cannot open %s", path.c_str());
        return {};
    }
    // The picture's size and the duration, for the position and the scaled height.
    libvlc_media_parse_with_options(m, libvlc_media_parse_local, 3000);
    for (int i = 0; i < 350 && libvlc_media_get_parsed_status(m) == 0 && !quitting_; ++i)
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
    if (vw <= 0 || vh <= 0 || quitting_) {
        if (!quitting_)
            WNK_LOGW(kCat, "no video size for %s (parse status %d, %u tracks)", path.c_str(),
                     static_cast<int>(libvlc_media_get_parsed_status(m)), n);
        libvlc_media_release(m);
        return {};
    }
    const libvlc_time_t duration = libvlc_media_get_duration(m);
    for (const char *o : {":no-audio", ":no-spu", ":no-sub-autodetect-file", ":input-fast-seek", ":avcodec-hw=none",
                          ":no-video-title-show"})
        libvlc_media_add_option(m, o);
    if (duration > 0) {
        const double start = std::min(duration * 0.2 / 1000.0, 600.0);
        libvlc_media_add_option(m, (":start-time=" + std::to_string(start)).c_str());
    }

    const int width = kWidth, height = std::max(2, (kWidth * vh / vw) & ~1);
    std::vector<uint8_t> pixels;
    // 8 s at most, given up at once when the app quits.
    if (!vlc_first_picture(m, width, height, 8000, [this] { return quitting_.load(); }, &pixels)) {
        WNK_LOGW(kCat, "no picture from %s", path.c_str());
        return {};
    }
    WNK_LOGI(kCat, "%s in %lld ms", path.c_str(),
             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()));
    return bmp_from_bgra(pixels.data(), width, height);
}

#else

std::string Thumbnails::make(const std::string &) { return {}; }

#endif

}  // namespace vplayer
