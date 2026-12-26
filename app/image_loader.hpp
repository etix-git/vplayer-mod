// SPDX-License-Identifier: GPL-3.0-or-later
//
// Gets pictures ready for the viewer. What the kit's image loader reads as it is (a local PNG, an
// upright JPEG within its limits...) goes straight to it. The rest is made on a thread of its own
// (images.hpp: image_route) and kept in a BoundedFileCache folder (bounded_cache.hpp), from where the
// viewer shows it: JPEGs to turn upright or too large for the kit, files on shares (read through
// libVLC), formats only libVLC decodes.
//
// One job at a time: the viewer's current picture first, then its neighbours (prefetch). Leaving a
// picture cancels its job, a read on a share included (VLC's interrupt).
#pragma once

#include "bounded_cache.hpp"
#include "images.hpp"
#include "vlc_still.hpp"

#include "wnk/async/async.hpp"
#include "wnk/platform/files.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

struct libvlc_instance_t;

namespace vplayer {

class ImageLoader {
 public:
    enum class Problem : uint8_t { None, TooLarge, NoSpace, Unsupported, NotReady, Failed };
    struct Result {
        std::string url;              // for the kit's ImageView (file:// or the address); empty on failure
        Problem problem = Problem::None;
        std::string detail;           // for the log
        ImageRoute route = ImageRoute::Unsupported;
        int width = 0, height = 0;    // the picture's own size, when known
    };
    using Callback = std::function<void(const Result &)>;

    // The size pictures are made at: the UI's (logical pixels, as the viewer shows them).
    static constexpr int kScreenW = 1920, kScreenH = 1080;
    // A file read from a share is at most this big.
    static constexpr size_t kMaxFetchBytes = 64u << 20;

    // `cache_dir` is created if missing (empty: nothing is made, only the direct route works).
    ImageLoader(std::string cache_dir, CacheLimits limits, wnk::async::MainDispatcher &main);
    ~ImageLoader();  // shutdown()
    ImageLoader(const ImageLoader &) = delete;
    ImageLoader &operator=(const ImageLoader &) = delete;

    // libVLC, once it runs (any thread). Until then shares and libVLC's formats report NotReady.
    void set_vlc(libvlc_instance_t *vlc) { vlc_ = vlc; }
    // Stops the worker (a job under way is cancelled) and waits for it: before libVLC goes. Requests
    // made after it never run, and their callbacks never come.
    void shutdown();

    // Main thread. `done` runs once on the main thread unless the ticket is cancelled first.
    uint64_t request(const wnk::platform::FileEntry &e, Callback done);
    void cancel(uint64_t ticket);
    // Makes `e` ahead of time when it needs making (no callback), after the requests.
    void prefetch(const wnk::platform::FileEntry &e);
    void clear_prefetch();

    // The job itself, on the calling thread (the worker; tests).
    Result make(const wnk::platform::FileEntry &e, VlcCancel &cancel);

 private:
    struct Job {
        uint64_t ticket = 0;  // 0: a prefetch
        wnk::platform::FileEntry entry;
        Callback done;
        std::shared_ptr<VlcCancel> cancel = std::make_shared<VlcCancel>();
    };
    void run();
    Result from_cache_or(const std::string &name, Result r, const std::function<bool(std::string *, Result &)> &make_bytes);
    Result store(const std::string &name, const std::string &bytes, Result r);

    std::unique_ptr<BoundedFileCache> cache_;
    std::atomic<libvlc_instance_t *> vlc_{nullptr};
    wnk::async::MainDispatcher &main_;
    wnk::async::Lifetime lifetime_;  // checked by the results posted to the main thread

    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> requests_, prefetches_;
    std::shared_ptr<VlcCancel> running_cancel_;  // the job being made
    bool running_prefetch_ = false;
    bool stop_ = false;
    std::thread thread_;
    // Main thread: the requests whose callbacks are still due, by ticket.
    uint64_t next_ticket_ = 1;
    std::map<uint64_t, std::shared_ptr<VlcCancel>> live_;
};

}  // namespace vplayer
