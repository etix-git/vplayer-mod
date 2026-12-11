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
//   image-fade     image_fade.*         compat::FadeInImage: a picture drawn    an ImageView with no
//                                       only once loaded, faded in over the     grey placeholder blink
//                                       icon under it (no grey placeholder)     (a fade-in, or a memory
//                                                                               hit in the same frame)
//   cell-refresh   cell_refresh.hpp     compat::for_each_live_cell: change the  a CollectionView that
//                                       cells on screen in place instead of     changes one cell, or a
//                                       set_items() making them all again       set_items() that keeps
//                                                                               the cells
//
// Where the rest of the app touches this layer:
//   - image-ext: compat::fix_kind on Browse's listing (pages.cpp), compat::file_kind in network.cpp
//     (net_kind, parse_payload_launch). Without it: platform::file_kind as it is;
//   - exif, decode-limits: images.cpp, the JPEG branch of route_local() and of route_fetched()
//     (compat::jpeg_needs_prepare), ImageRoute::PrepareJpeg (images.hpp) and its case in
//     image_loader.cpp (compat::prepare_jpeg). Without them: a JPEG takes the other kit formats' way;
//   - image-fade: ui/theme.cpp, the icon layer and the picture slot of Tile and ListRow (icon_layer,
//     put_image). Without it: ImageView in their place;
//   - cell-refresh: HomePage::update and BrowsePage::update (pages.cpp) put a new thumbnail into the
//     tiles on screen (ui::set_thumbnail, ItemsView::collection). Without it: show_rail/show_items;
//   - CMakeLists.txt: the block marked KIT-GAP(decode-limits) that links libjpeg, and these sources.
//
// Removing a gap: delete its files and the lines above that use them (grep KIT-GAP), then the canary.
#pragma once

#include "kit_compat/exif.hpp"
#include "kit_compat/image_kinds.hpp"
#include "kit_compat/jpeg_prepare.hpp"
// image_fade.hpp and cell_refresh.hpp are included where they are used: they need the kit's UI, which
// the code including this header (images.cpp, image_loader.cpp) does not link.
