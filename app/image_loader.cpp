// SPDX-License-Identifier: GPL-3.0-or-later
#include "image_loader.hpp"

#include "kit_compat/kit_compat.hpp"
#include "still_encode.hpp"

#include "wnk/image/image.hpp"
#include "wnk/log.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <utility>

namespace vplayer {

namespace {

constexpr const char *kCat = "images";
constexpr size_t kHeadBytes = 256u << 10;  // enough for a JPEG's EXIF and frame header

std::string read_head(const std::string &path, size_t n) {
    std::ifstream f(path, std::ios::binary);
    std::string s(n, '\0');
    f.read(&s[0], static_cast<std::streamsize>(n));
    s.resize(static_cast<size_t>(std::max<std::streamsize>(0, f.gcount())));
    return s;
}

const char *problem_name(ImageLoader::Problem p) {
    switch (p) {
        case ImageLoader::Problem::None: return "ok";
        case ImageLoader::Problem::TooLarge: return "too large";
        case ImageLoader::Problem::NoSpace: return "no space";
        case ImageLoader::Problem::Unsupported: return "unsupported";
        case ImageLoader::Problem::NotReady: return "libVLC not ready";
        case ImageLoader::Problem::Failed: return "failed";
    }
    return "?";
}

}  // namespace

ImageLoader::ImageLoader(std::string cache_dir, CacheLimits limits, wnk::async::MainDispatcher &main) : main_(main) {
    if (!cache_dir.empty()) {
        cache_ = std::make_unique<BoundedFileCache>(std::move(cache_dir), "img", limits);
        if (cache_->usable()) {
            WNK_LOGI(kCat, "cache %s: %zu files, %llu KiB (at most %zu, %llu KiB)", cache_->dir().c_str(),
                     cache_->entries(), static_cast<unsigned long long>(cache_->bytes() >> 10), limits.max_entries,
                     static_cast<unsigned long long>(limits.max_bytes >> 10));
        } else {
            WNK_LOGW(kCat, "no cache folder at %s: only pictures the kit reads as they are", cache_->dir().c_str());
            cache_.reset();
        }
    }
    thread_ = std::thread([this] { run(); });
}

ImageLoader::~ImageLoader() {
    shutdown();
    alive_.reset();
}

void ImageLoader::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
        if (running_cancel_) running_cancel_->cancel();
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

uint64_t ImageLoader::request(const wnk::platform::FileEntry &e, Callback done) {
    Job job;
    job.ticket = next_ticket_++;
    job.entry = e;
    job.done = std::move(done);
    live_[job.ticket] = job.cancel;
    const uint64_t ticket = job.ticket;
    {
        std::lock_guard<std::mutex> lock(mu_);
        requests_.push_back(std::move(job));
    }
    cv_.notify_all();
    return ticket;
}

void ImageLoader::cancel(uint64_t ticket) {
    const auto it = live_.find(ticket);
    if (it == live_.end()) return;
    it->second->cancel();  // a job under way stops; a result on its way is dropped
    live_.erase(it);
    std::lock_guard<std::mutex> lock(mu_);
    requests_.erase(std::remove_if(requests_.begin(), requests_.end(), [ticket](const Job &j) { return j.ticket == ticket; }),
                    requests_.end());
}

void ImageLoader::prefetch(const wnk::platform::FileEntry &e) {
    Job job;
    job.entry = e;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto &j : prefetches_)
            if (j.entry.path == e.path) return;
        prefetches_.push_back(std::move(job));
    }
    cv_.notify_all();
}

void ImageLoader::clear_prefetch() {
    std::lock_guard<std::mutex> lock(mu_);
    prefetches_.clear();
    if (running_prefetch_ && running_cancel_) running_cancel_->cancel();
}

void ImageLoader::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [this] { return stop_ || !requests_.empty() || !prefetches_.empty(); });
            if (stop_) return;
            auto &from = !requests_.empty() ? requests_ : prefetches_;
            job = std::move(from.front());
            from.pop_front();
            running_cancel_ = job.cancel;
            running_prefetch_ = job.ticket == 0;
        }
        const auto t0 = std::chrono::steady_clock::now();
        Result r = make(job.entry, *job.cancel);
        {
            std::lock_guard<std::mutex> lock(mu_);
            running_cancel_.reset();
            running_prefetch_ = false;
        }
        if (job.ticket != 0 || r.route != ImageRoute::Direct)  // a neighbour shown as it is: nothing was made
            WNK_LOGI(kCat, "%s%s: %s, %s%s%s in %lld ms", job.ticket == 0 ? "ahead: " : "", job.entry.name.c_str(),
                     route_name(r.route), problem_name(r.problem), r.detail.empty() ? "" : ": ", r.detail.c_str(),
                     static_cast<long long>(
                         std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()));
        if (job.ticket == 0 || !job.done) continue;
        main_.post([this, alive = std::weak_ptr<bool>(alive_), ticket = job.ticket, cancel = job.cancel,
                    done = std::move(job.done), r = std::move(r)] {
            if (!alive.lock() || cancel->cancelled()) return;
            live_.erase(ticket);
            done(r);
        });
    }
}

ImageLoader::Result ImageLoader::store(const std::string &name, const std::string &bytes, Result r) {
    std::string path;
    const auto put = cache_->put(name, bytes, &path);
    if (put == BoundedFileCache::PutResult::Ok) {
        r.url = "file://" + path;
    } else {
        r.problem = put == BoundedFileCache::PutResult::NoSpace    ? Problem::NoSpace
                    : put == BoundedFileCache::PutResult::TooLarge ? Problem::TooLarge
                                                                   : Problem::Failed;
        r.detail = std::string("cache: ") + BoundedFileCache::result_name(put);
    }
    WNK_LOGI(kCat, "cache: %zu files, %llu KiB (%s)", cache_->entries(), static_cast<unsigned long long>(cache_->bytes() >> 10),
             BoundedFileCache::result_name(put));
    return r;
}

ImageLoader::Result ImageLoader::from_cache_or(const std::string &name, Result r,
                                               const std::function<bool(std::string *, Result &)> &make_bytes) {
    if (!cache_) {
        r.problem = Problem::Failed;
        r.detail = "no cache folder";
        return r;
    }
    if (const std::string path = cache_->find(name); !path.empty()) {
        r.url = "file://" + path;
        r.detail = "from the cache";
        return r;
    }
    std::string bytes;
    if (!make_bytes(&bytes, r)) return r;
    return store(name, bytes, std::move(r));
}

ImageLoader::Result ImageLoader::make(const wnk::platform::FileEntry &e, VlcCancel &cancel) {
    Result r;
    const std::string &loc = e.path;
    const bool remote = loc.find("://") != std::string::npos;
    const bool http = loc.rfind("http://", 0) == 0 || loc.rfind("https://", 0) == 0;
    libvlc_instance_t *vlc = vlc_.load();
    const uint64_t file_max = cache_ ? cache_->limits().max_file_bytes : 0;

    // The picture made by an encoder, within the cache's file limit.
    auto encode = [file_max](const wnk::image::ImageRGBA &img, std::string *bytes, Result &rr) {
        *bytes = encode_jpeg_within(img, file_max);
        if (bytes->empty()) {
            rr.problem = Problem::Failed;
            rr.detail = "could not be encoded";
            return false;
        }
        return true;
    };
    // libVLC decodes it (and reads it, from a share).
    auto grab = [&](std::string *bytes, Result &rr) {
        rr.route = ImageRoute::ViaVlc;
        if (vlc == nullptr) {
            rr.problem = Problem::NotReady;
            return false;
        }
        wnk::image::ImageRGBA img;
        int sw = 0, sh = 0;
        if (!vlc_grab_still(vlc, loc, kScreenW, kScreenH, &img, &sw, &sh, &rr.detail, cancel)) {
            rr.problem = rr.detail == "too large" ? Problem::TooLarge : Problem::Failed;
            return false;
        }
        rr.width = sw;
        rr.height = sh;
        return encode(img, bytes, rr);
    };
    // KIT-GAP(decode-limits), KIT-GAP(exif): a JPEG turned upright and fitted here.
    auto prepare = [&](const std::string *data, std::string *bytes, Result &rr) {
        const auto p = compat::prepare_jpeg(loc, data, kScreenW, kScreenH);
        if (!p.image) {
            rr.problem = Problem::Failed;
            rr.detail = p.error;
            return false;
        }
        if (p.source_width > 0) rr.width = p.source_width, rr.height = p.source_height;
        return encode(*p.image, bytes, rr);
    };

    if (!remote) {
        struct stat st {};
        if (::stat(loc.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
            r.problem = Problem::Failed;
            r.detail = "cannot be read";
            return r;
        }
        const uint64_t size = static_cast<uint64_t>(st.st_size);
        const std::string head = read_head(loc, kHeadBytes);
        const ImageInfo info = probe_image(head);
        r.width = info.width;
        r.height = info.height;
        r.route = route_local(e.name, size, head);
        const std::string name = still_name(loc, size, static_cast<int64_t>(st.st_mtime));
        switch (r.route) {
            case ImageRoute::Direct: r.url = "file://" + loc; return r;
            case ImageRoute::PrepareJpeg:
                return from_cache_or(name, r, [&](std::string *bytes, Result &rr) { return prepare(nullptr, bytes, rr); });
            case ImageRoute::ViaVlc: return from_cache_or(name, r, grab);
            case ImageRoute::TooLarge: r.problem = Problem::TooLarge; return r;
            default: r.problem = Problem::Unsupported; return r;
        }
    }
    if (http && vlc == nullptr) {  // the host, or before libVLC runs: the kit fetches it as it is
        r.route = ImageRoute::Direct;
        r.url = loc;
        return r;
    }
    if (vlc == nullptr) {
        r.problem = Problem::NotReady;
        return r;
    }
    const std::string name = still_name(loc, e.size, e.modified_s);
    r.route = ImageRoute::ViaVlc;  // libVLC reads it; the fetched bytes may take another route below
    if (vlc_image(e.name)) return from_cache_or(name, r, grab);
    // Read whole through libVLC, then as a local file would be.
    return from_cache_or(name, r, [&](std::string *bytes, Result &rr) {
        std::string data;
        const FetchResult f = vlc_fetch(vlc, loc, kMaxFetchBytes, &data, &rr.detail, cancel);
        if (f != FetchResult::Ok) {
            rr.problem = f == FetchResult::TooLarge ? Problem::TooLarge : Problem::Failed;
            return false;
        }
        const ImageInfo info = probe_image(data);
        rr.width = info.width;
        rr.height = info.height;
        rr.route = route_fetched(e.name, data, file_max);
        switch (rr.route) {
            case ImageRoute::Copy: *bytes = std::move(data); return true;
            case ImageRoute::PrepareJpeg: return prepare(&data, bytes, rr);
            case ImageRoute::Decode: {
                wnk::image::DecodeLimits limits;
                limits.animate = false;
                const auto d = wnk::image::decode_image(data, kScreenW, kScreenH, limits);
                if (d.image) return encode(*d.image, bytes, rr);
                return grab(bytes, rr);  // over the kit's limits: libVLC decodes these formats too
            }
            case ImageRoute::ViaVlc: return grab(bytes, rr);
            case ImageRoute::TooLarge: rr.problem = Problem::TooLarge; return false;
            default: rr.problem = Problem::Unsupported; return false;
        }
    });
}

}  // namespace vplayer
