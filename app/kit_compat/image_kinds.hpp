// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(image-ext): picture extensions the kit's platform::file_kind does not know (kit_compat.hpp).
#pragma once

#include "wnk/platform/files.hpp"

#include <string>

namespace vplayer::compat {

// platform::file_kind, with these also as FileKind::Image: tif, tiff, tga, psd, ppm, pgm, pbm, pnm,
// jp2, j2k, qoi, exr, hdr, dds, pcx (libVLC decodes them) and jfif, jpe (JPEGs).
wnk::platform::FileKind file_kind(const std::string &name);

// The same correction for an entry listed by the kit: an `Other` named as above becomes `Image`.
void fix_kind(wnk::platform::FileEntry &e);

}  // namespace vplayer::compat
