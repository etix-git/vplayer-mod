// SPDX-License-Identifier: GPL-3.0-or-later
// KIT-GAP(exif): the kit's decoder shows a JPEG as stored, not as its EXIF orientation says
// (kit_compat.hpp).
#pragma once

#include "wnk/image/image.hpp"

#include <string>

namespace vplayer::compat {

// The EXIF Orientation (1..8) of a JPEG from its first bytes (the APP1 segments before the image
// data); 1 (as stored) when there is none or the bytes are not a JPEG.
int jpeg_orientation(const std::string &head);

// Orientations 5..8 turn the picture by a quarter: its width and height swap.
inline bool orientation_swaps(int orientation) { return orientation >= 5 && orientation <= 8; }

// Turns `image` (a still: its first frame) upright as `orientation` says: 2 mirrored, 3 turned 180°,
// 4 flipped, 5 transposed, 6 turned 90° clockwise, 7 transverse, 8 turned 90° anticlockwise.
void apply_orientation(wnk::image::ImageRGBA &image, int orientation);

}  // namespace vplayer::compat
