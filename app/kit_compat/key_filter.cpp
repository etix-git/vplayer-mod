// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(late-release): key_filter.hpp.
#include "kit_compat/key_filter.hpp"

#include <SDL.h>

namespace vplayer::compat {

bool release_queued(int scancode) {
    SDL_Event events[32];
    const int n = SDL_PeepEvents(events, 32, SDL_PEEKEVENT, SDL_KEYUP, SDL_KEYUP);
    for (int i = 0; i < n; ++i)
        if (events[i].key.keysym.scancode == scancode) return true;
    return false;
}

RepeatFilter::Verdict RepeatFilter::check(const wnk::input::KeyEvent &e, bool released) {
    if (!e.down || !e.repeat) return Verdict::Take;
    if (released) return Verdict::Released;
    if (repeat_taken_) return Verdict::Frame;
    repeat_taken_ = true;
    return Verdict::Take;
}

}  // namespace vplayer::compat
