// SPDX-License-Identifier: GPL-3.0-or-later
//
// Copies of a few settings for the next start, one line in a small file each (theme, focus, toast-place,
// bar-top): main() needs them before the UI exists, when the stored settings cannot be read yet. The
// folder is main.cpp's theme_cache_dir. A copy is written to a temporary file and renamed over the old
// one, so a start never reads half of it.
#pragma once

#include <cstddef>
#include <string>

namespace vplayer {

// The line in `dir`/`name`, without trailing blanks; empty when there is none.
std::string read_prefs_line(const std::string &dir, const char *name);
bool write_prefs_line(const std::string &dir, const char *name, const std::string &line);

// Everything inside one of the app's own folders removed, the folder itself kept (Settings → Reset all
// settings: these copies, the caches). Links are removed, never followed. Only an absolute path below
// the root; the number of entries removed (files and folders inside, counted at the top).
size_t empty_folder(const std::string &dir);

}  // namespace vplayer
