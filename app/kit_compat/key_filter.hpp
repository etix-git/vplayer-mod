// SPDX-License-Identifier: GPL-3.0-or-later
//
// KIT-GAP(late-release): on webOS one press of the remote could move the focus two places. SDL-webOS's
// Wayland keyboard (SDL_waylandevents.c, keyboard_handle_key) sends, when a key comes up, the repeats it
// counts as due by the compositor's release time, then the key-up. webOS hands the remote's key-up over
// late, often with the next press, so a key let go after ~0.5 s gets a repeat right before its release:
// a second move. The kit takes every repeat as a move. When the app is handed such a repeat, the key-up
// is already in SDL's queue: RepeatFilter drops it there, and keeps a held key to one repeat a frame
// (after a slow frame the waiting repeats ran the focus on past where the key was let go).
#pragma once

#include "wnk/input/input.hpp"

namespace vplayer::compat {

// Whether a key-up of `scancode` waits in SDL's event queue (the queue is left as it is).
bool release_queued(int scancode);

class RepeatFilter {
 public:
    enum class Verdict { Take, Released, Frame };

    // For each key event before the kit maps it; `released`: release_queued(e.scancode). Only repeats
    // are dropped (Released: its key-up is queued; Frame: one was taken this frame already).
    Verdict check(const wnk::input::KeyEvent &e, bool released);
    // At the start of each frame.
    void new_frame() { repeat_taken_ = false; }

 private:
    bool repeat_taken_ = false;
};

}  // namespace vplayer::compat
