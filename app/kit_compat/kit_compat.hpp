// SPDX-License-Identifier: GPL-3.0-or-later
//
// Work-arounds for what the kit (webos-native-app-kit, pinned by KIT_REF) does not do yet. Only this
// folder holds them, each marked KIT-GAP(<id>), so that moving to a kit that closes a gap means
// deleting code, not untangling it. tests/test_kit_compat.cpp has a canary per gap: it checks that the
// kit still lacks the feature, and fails on a kit that has it. Then delete what it names.
//
//   id             file                 what it does here                     delete once the kit has
//   image-ext      image_kinds.*        compat::file_kind: platform::file_kind  these extensions in
//                                       plus tif, tiff, tga, psd, ppm, pgm,     platform::file_kind
//                                       pbm, pnm, jp2, j2k, qoi, exr, hdr, dds,
//                                       pcx, jfif, jpe
//   exif           exif.*               EXIF orientation of a JPEG, and         EXIF orientation applied
//                                       turning the pixels upright              in image::decode_image
//   decode-limits  jpeg_prepare.*       JPEGs the kit refuses or cannot read    larger decode limits set
//                                       (over 16 MiB or 8192 px, CMYK):         by the app (AppConfig),
//                                       decoded already scaled (libjpeg on the  decoding at a reduced
//                                       TV), fitted and upright                 scale, CMYK
//
// Where the rest of the app touches this layer:
//   - image-ext: compat::fix_kind on Browse's listing (pages.cpp), compat::file_kind in network.cpp
//     (net_kind, parse_payload_launch). Without it: platform::file_kind as it is;
//   - exif, decode-limits: images.cpp, the JPEG branch of route_local() and of route_fetched()
//     (compat::jpeg_needs_prepare), ImageRoute::PrepareJpeg (images.hpp) and its case in
//     image_loader.cpp (compat::prepare_jpeg). Without them: a JPEG takes the other kit formats' way;
//   - CMakeLists.txt: the block marked KIT-GAP(decode-limits) that links libjpeg, and these sources.
//
// Removing a gap: delete its files and the lines above that use them (grep KIT-GAP), then the canary.
#pragma once

#include "kit_compat/exif.hpp"
#include "kit_compat/image_kinds.hpp"
#include "kit_compat/jpeg_prepare.hpp"
