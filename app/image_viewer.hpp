// SPDX-License-Identifier: GPL-3.0-or-later
//
// The picture viewer: one picture on the whole screen, fitted, on black. Left and Right go to the
// previous and next picture of the list (the folder's pictures, or what another app sent), OK shows
// or hides the name and details (they show for a few seconds after each change), Back leaves.
// Animated GIF and WebP play. The pictures come from the ImageLoader (image_loader.hpp).
#pragma once

#include "image_loader.hpp"
#include "pages.hpp"

#include "wnk/platform/files.hpp"
#include "wnk/ui/navigation.hpp"
#include "wnk/ui/widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vplayer {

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
    void open(wnk::ui::Ui &ui, size_t index);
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

    wnk::ui::View *catcher_ = nullptr;  // takes the focus and the remote's keys
    wnk::ui::ImageView *image_ = nullptr;
    wnk::ui::Spinner *spinner_ = nullptr;
    wnk::ui::Label *message_ = nullptr;
    wnk::ui::View *info_ = nullptr;
    wnk::ui::Label *title_ = nullptr;
    wnk::ui::Label *detail_ = nullptr;
};

}  // namespace vplayer
