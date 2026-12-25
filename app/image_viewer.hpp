// SPDX-License-Identifier: GPL-3.0-or-later
//
// The picture viewer: one picture on the whole screen, fitted, on black. Left and Right go to the
// previous and next picture of the list (the folder's pictures, or what another app sent), OK shows
// or hides the name and details (they show for a few seconds after each change), Back leaves.
// Down shows a panel as the video player's bar: previous, play/pause, next; it never shows by
// itself, and Up, Back or a few idle seconds (the bar's "Hide after") hide it. It opens paused:
// play starts a slideshow, a picture every Settings → "Slideshow interval" seconds, back to the
// first after the last. The remote's play/pause keys work with the panel hidden too.
// Animated GIF and WebP play. The pictures come from the ImageLoader (image_loader.hpp).
#pragma once

#include "image_loader.hpp"
#include "pages.hpp"

#include "wnk/app/wake_lock.hpp"
#include "wnk/platform/files.hpp"
#include "wnk/ui/navigation.hpp"
#include "wnk/ui/widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vplayer {

namespace ui {
class IconButton;
}

class ImageViewerScreen : public wnk::ui::Screen {
 public:
    ImageViewerScreen(Services &services, std::shared_ptr<ImageLoader> loader, std::vector<wnk::platform::FileEntry> queue, size_t index);
    ~ImageViewerScreen() override;

    void on_show(wnk::ui::Ui &ui) override;
    void on_hide(wnk::ui::Ui &ui) override;
    bool on_back(wnk::ui::Ui &ui) override;
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void update(wnk::ui::Ui &ui, float dt) override;

    // Started by another app (the system player's payload): leaving does not return to Pylon's
    // screens; the hook takes over (quits). Null: back to Pylon's screens.
    using LeaveHook = std::function<void(wnk::ui::Ui &)>;
    void set_on_leave(LeaveHook hook) { on_leave_ = std::move(hook); }
    void close(wnk::ui::Ui &ui);

    const wnk::platform::FileEntry &current() const { return queue_[index_]; }

 private:
    // `quiet`: the slideshow's step, without the name and details popping up.
    void open(wnk::ui::Ui &ui, size_t index, bool quiet = false);
    void step(wnk::ui::Ui &ui, int by);  // the previous (-1) or next (+1) picture, if there is one
    void show_panel(wnk::ui::Ui &ui);
    void hide_panel(wnk::ui::Ui &ui);
    void toggle_slideshow(wnk::ui::Ui &ui);
    float slide_seconds() const;
    void loaded(const ImageLoader::Result &r);
    void show_problem(const std::string &text);
    void set_info(bool visible, float seconds = 0);
    void update_details();

    Services &s_;
    std::shared_ptr<ImageLoader> loader_;  // shared: the app object goes before its screens
    std::vector<wnk::platform::FileEntry> queue_;
    size_t index_ = 0;
    LeaveHook on_leave_;
    uint64_t ticket_ = 0;
    bool closing_ = false;
    bool started_ = false;
    bool reported_ = false;  // the current picture's outcome is logged
    int width_ = 0, height_ = 0;  // the current picture's own size, when known
    float info_left_ = 0;    // seconds the details still show by themselves (0: until OK)
    bool playing_ = false;   // the slideshow runs
    float slide_left_ = 0;   // seconds until its next picture, counted once the current one shows
    float idle_s_ = 0;       // seconds the open panel saw no key
    wnk::app::WakeLock wake_;  // held while the slideshow runs: no screensaver

    wnk::ui::View *catcher_ = nullptr;  // takes the focus and the remote's keys
    wnk::ui::ImageView *image_ = nullptr;
    wnk::ui::Spinner *spinner_ = nullptr;
    wnk::ui::Label *message_ = nullptr;
    wnk::ui::View *info_ = nullptr;
    wnk::ui::Label *title_ = nullptr;
    wnk::ui::Label *detail_ = nullptr;
    wnk::ui::View *bar_ = nullptr;  // the panel: previous, play/pause, next
    ui::IconButton *prev_btn_ = nullptr, *play_btn_ = nullptr, *next_btn_ = nullptr;
};

}  // namespace vplayer
