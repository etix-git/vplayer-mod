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
//   focus-speed    ui_private.*         compat::quicken_focus_ring and          a spring rate the app
//                                       quicken_scrolling: the focus ring and   can set (Theme or the
//                                       the lists' scrolling twice as quick     views)
//   live-theme     ui_private.*         compat::live_theme: the Ui's own Theme  Ui::set_theme, or a
//                                       (private), changed while the app runs   Theme read live
//   late-release   key_filter.*         compat::RepeatFilter: drops the repeat  a key mapper that drops
//                                       SDL-webOS adds before a late key-up,    a repeat whose key-up
//                                       and a held key's past one a frame       is already queued
//   choice-measure choice_measure.hpp   compat::CachedChoice: a Choice that     a Choice that keeps its
//                                       measures its options once, not each     value's width
//                                       time it is drawn
//   dialog-buttons dialog_buttons.*     compat::fit_dialog_buttons: a dialog's  a Dialog that breaks its
//                                       buttons in rows or one under another    buttons into rows
//                                       when one row is wider than its panel
//
// Where the rest of the app touches this layer:
//   - image-ext: compat::fix_kind on Browse's listing (pages.cpp), compat::file_kind in network.cpp
//     (net_kind, parse_payload_launch). Without it: platform::file_kind as it is;
//   - exif, decode-limits: images.cpp, the JPEG branch of route_local() and of route_fetched()
//     (compat::jpeg_needs_prepare), ImageRoute::PrepareJpeg (images.hpp) and its case in
//     image_loader.cpp (compat::prepare_jpeg). Without them: a JPEG takes the other kit formats' way;
//   - image-fade: ui/theme.cpp, the icon layer and the picture slot of Tile and ListRow (icon_layer,
//     put_image). Without it: ImageView in their place;
//   - cell-refresh: HomePage::update, BrowsePage::update (pages.cpp) and VideosPage::update
//     (videos_page.cpp) put a new thumbnail into the tiles on screen (ui::set_thumbnail,
//     ItemsView::collection). Without it: show_rail/show_items;
//   - focus-speed: App::on_start (quicken_focus_ring) and App::on_frame (quicken_scrolling: the top
//     dialog each frame, the screens once a second) in main.cpp. Without it: the kit's speed;
//   - live-theme: ui::apply_focus (ui/theme.cpp), from App::set_focus and App::on_start (main.cpp).
//     Without it: the focus colour from the next start, from its copy (read_focus_cache);
//   - late-release: App::on_key and App::on_frame (new_frame) in main.cpp. Without it: the kit's
//     on_key, every repeat a move;
//   - choice-measure: ui::CachedChoice (ui/theme.hpp) names it for Settings and the player's panel.
//     Without it: using CachedChoice = wnk::ui::Choice;
//   - dialog-buttons: ui::show_dialog (ui/dialogs.cpp), which the app calls instead of
//     Ui::show_dialog. Without it: show_dialog only shows the dialog;
//   - CMakeLists.txt: the block marked KIT-GAP(decode-limits) that links libjpeg, and these sources.
//
// Removing a gap: delete its files and the lines above that use them (grep KIT-GAP), then the canary.
#pragma once

#include "kit_compat/exif.hpp"
#include "kit_compat/image_kinds.hpp"
#include "kit_compat/jpeg_prepare.hpp"
// image_fade.hpp, cell_refresh.hpp, ui_private.hpp, key_filter.hpp, choice_measure.hpp and dialog_buttons.hpp are included where they are used: they need the kit's UI or SDL, which
// the code including this header (images.cpp, image_loader.cpp) does not link.
