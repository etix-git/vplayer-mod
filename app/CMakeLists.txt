# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.22)
project(vplayer LANGUAGES C CXX)

# The kit: -DWNK_KIT_DIR=..., else $WNK_KIT_DIR, else where it was when tools/new-app.py made this.
# A relative path is taken from this folder (a git submodule at kit/ would be "kit").
if (DEFINED ENV{WNK_KIT_DIR})
    set(_kit_default "$ENV{WNK_KIT_DIR}")
else ()
    set(_kit_default "../../native-webos/webos-native-app-kit")
endif ()
set(WNK_KIT_DIR "${_kit_default}" CACHE PATH "The webOS native app kit (absolute, or relative to this folder)")
get_filename_component(_kit "${WNK_KIT_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if (NOT EXISTS "${_kit}/cmake/WnkApp.cmake")
    message(FATAL_ERROR "The webOS native app kit is not at ${_kit}: set WNK_KIT_DIR")
endif ()
# set(WNK_FFMPEG ON)  # media playback: see the kit's docs/AGENT-APP-GUIDE.md, "Media playback"
include("${_kit}/cmake/WnkApp.cmake")

# Translations: i18n/<tag>.json in the source tree, embedded in the executable at build time (the
# package carries no catalog files; tr.hpp). Editing a catalog regenerates i18n_embedded.cpp.
file(GLOB VPLAYER_I18N_JSON CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.json")
list(SORT VPLAYER_I18N_JSON)
set(VPLAYER_I18N_CPP "${CMAKE_CURRENT_BINARY_DIR}/i18n_embedded.cpp")
add_custom_command(OUTPUT "${VPLAYER_I18N_CPP}"
        COMMAND "${CMAKE_COMMAND}" "-DOUT=${VPLAYER_I18N_CPP}" "-DINPUTS=${VPLAYER_I18N_JSON}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_i18n.cmake"
        DEPENDS ${VPLAYER_I18N_JSON} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_i18n.cmake"
        COMMENT "Embedding translations: i18n/*.json"
        VERBATIM)
add_library(vplayer_tr STATIC tr.cpp "${VPLAYER_I18N_CPP}")
target_include_directories(vplayer_tr PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vplayer_tr PUBLIC wnk_i18n wnk_logging)

add_executable(vplayer main.cpp vlc_engine.cpp library.cpp pages.cpp ui/theme.cpp ui/nav_rail.cpp ui/settings_screen.cpp ui/palette.cpp ui/backdrop.cpp ui/font_screen.cpp font_catalog.cpp ui/fit.cpp ui/dialogs.cpp network.cpp network_page.cpp vlc_dialogs.cpp history.cpp app_settings.cpp subtitle_look.cpp clock_look.cpp playlist.cpp playlists_page.cpp music.cpp music_page.cpp search.cpp thumbnails.cpp opensubtitles.cpp root_usb.cpp subtitle_encoding.cpp play_queue.cpp video_library.cpp videos_page.cpp
        default_player.cpp bounded_cache.cpp images.cpp still_encode.cpp vlc_still.cpp image_loader.cpp image_viewer.cpp toast_place.cpp prefs_copy.cpp pip.cpp
        kit_compat/image_kinds.cpp kit_compat/exif.cpp kit_compat/jpeg_prepare.cpp kit_compat/image_fade.cpp kit_compat/ui_private.cpp
        kit_compat/key_filter.cpp kit_compat/dialog_buttons.cpp
        player/frame_sink.cpp player/vlc_playback.cpp player/vlc_vars.cpp player/demo_playback.cpp player/video_view.cpp
        player/player_screen.cpp player/vlc_source.cpp player/hw_playback.cpp player/subtitle_text.cpp player/text_subtitles.cpp
        player/subtitle_bitmap.cpp player/dovi_detect.cpp player/clock_view.cpp player/fallback_fonts.cpp player/fonted_subtitle_view.cpp
        player/ebml.cpp player/mkv_attachments.cpp player/teletext.cpp player/cea608.cpp player/cea708.cpp)
# ../modules: the wnk_bridge contract (wnk_bridge/wnk_bridge.h) shared with our VLC stream output.
target_include_directories(vplayer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../modules")
# The kit's playback controller and the TV's decoders (Starfish, NDL; dlopened, never DT_NEEDED).
target_link_libraries(vplayer PRIVATE vplayer_tr wnk_app wnk_media wnk_media_ui wnk_media_starfish wnk_media_ndl)
target_include_directories(vplayer SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")  # nlohmann/json.hpp

# libVLC, cross-built by ../libvlc/build.sh: headers in its stage, the stripped runtime (libvlc,
# libvlccore, plugins, lua) laid out as it goes into the package. The host build has no libVLC yet
# and compiles VlcEngine as a stub.
set(VPLAYER_LIBVLC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../build/libvlc" CACHE PATH "libVLC build output (libvlc/build.sh)")
set(_vlc_runtime "${VPLAYER_LIBVLC_DIR}/runtime")
set(_vlc_include "${VPLAYER_LIBVLC_DIR}/stage/usr/include")
set(VPLAYER_LIBVLC_PACKAGE_DIRS)
if (WNK_WEBOS AND EXISTS "${_vlc_runtime}/lib/libvlc.so.5" AND EXISTS "${_vlc_include}/vlc/vlc.h")
    message(STATUS "vplayer: libVLC from ${VPLAYER_LIBVLC_DIR}")
    target_compile_definitions(vplayer PRIVATE VPLAYER_HAVE_LIBVLC=1)
    target_include_directories(vplayer SYSTEM PRIVATE "${_vlc_include}")
    target_include_directories(vplayer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../modules/wnk_keystore")
    # VLC's plugin headers (they include one another by bare name), for the two files that need them.
    set_source_files_properties(player/vlc_vars.cpp vlc_still.cpp PROPERTIES COMPILE_OPTIONS "-isystem;${_vlc_include}/vlc/plugins")
    target_link_libraries(vplayer PRIVATE "${_vlc_runtime}/lib/libvlc.so.5" "${_vlc_runtime}/lib/libvlccore.so.9")
    target_link_options(vplayer PRIVATE "LINKER:-rpath-link,${_vlc_runtime}/lib")  # libvlccore.so.9
    # lib/ (libvlc.so.5, libvlccore.so.9, vlc/plugins, vlc/lua) and share/ (vlc/lua) are merged into
    # the package's own lib/ and share/.
    set(VPLAYER_LIBVLC_PACKAGE_DIRS "${_vlc_runtime}/lib" "${_vlc_runtime}/share")
elseif (WNK_WEBOS)
    message(WARNING "vplayer: no libVLC at ${VPLAYER_LIBVLC_DIR} (run ../libvlc/build.sh); building without it")
endif ()

# KIT-GAP(decode-limits): libjpeg (IJG 10, static, from libVLC's contribs: the same build as inside its
# jpeg plugin) for kit_compat/jpeg_prepare.cpp, the one file that includes it (kit_compat.hpp). Without
# it (the host) that file decodes with the kit's decoder. Delete with kit_compat/jpeg_prepare.*.
set(_vlc_contrib "${VPLAYER_LIBVLC_DIR}/contrib/arm-webos-linux-gnueabi")
if (WNK_WEBOS AND EXISTS "${_vlc_contrib}/lib/libjpeg.a" AND EXISTS "${_vlc_contrib}/include/jpeglib.h")
    set_source_files_properties(kit_compat/jpeg_prepare.cpp PROPERTIES
            COMPILE_DEFINITIONS VPLAYER_HAVE_LIBJPEG=1 COMPILE_OPTIONS "-isystem;${_vlc_contrib}/include")
    target_link_libraries(vplayer PRIVATE "${_vlc_contrib}/lib/libjpeg.a")
endif ()

# CD/DVD drives: the programs scripts/usb-mount.sh mounts a disc with through the TV's FUSE, as dvd/bin/
# in the package (dvd/README.txt: what each is, licences). discfs is ours (dvd/discfs.c: probe, unlock,
# udf, cdda), linked fully statically: glibc from the NDK and libVLC's contribs libudfread, libdvdcss,
# libcdio and libfuse, so on the TV it needs only the kernel's FUSE, on any webOS. fuseiso is a contrib's
# program (libfuse in it, glib and glibc the TV's). Without those contribs (the host, a build/libvlc
# from before 0.1.5) the package has no dvd/ and the script leaves drives alone.
set(VPLAYER_DVD_DIRS)
set(_dvd_inputs "${_vlc_contrib}/lib/libudfread.a" "${_vlc_contrib}/lib/libcdio.a" "${_vlc_contrib}/lib/libdvdcss.a"
        "${_vlc_contrib}/lib/libfuse.a" "${_vlc_contrib}/bin/fuseiso")
set(_dvd_missing)
foreach (_f IN LISTS _dvd_inputs)
    if (NOT EXISTS "${_f}")
        list(APPEND _dvd_missing "${_f}")
    endif ()
endforeach ()
if (WNK_WEBOS AND NOT _dvd_missing)
    find_package(Threads REQUIRED)
    set(_dvd_out "${CMAKE_CURRENT_BINARY_DIR}/pkg-dvd/dvd")
    add_executable(discfs dvd/discfs.c dvd/cdprobe.c dvd/udffs.c dvd/cddafs.c)
    set_target_properties(discfs PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${_dvd_out}/bin" C_STANDARD 11
            SKIP_BUILD_RPATH TRUE)
    target_compile_definitions(discfs PRIVATE _FILE_OFFSET_BITS=64)
    target_include_directories(discfs SYSTEM PRIVATE "${_vlc_contrib}/include/fuse" "${_vlc_contrib}/include")
    # -static: no ld-linux.so.3, no library of the TV's (glibc 2.12's static libc warns of dlopen and
    # getpwuid, which discfs never reaches: dvd/discfs.c). librt: clock_gettime, for libfuse.
    target_link_options(discfs PRIVATE -static -s)
    target_link_libraries(discfs PRIVATE "${_vlc_contrib}/lib/libudfread.a" "${_vlc_contrib}/lib/libdvdcss.a"
            "${_vlc_contrib}/lib/libcdio.a" "${_vlc_contrib}/lib/libfuse.a" Threads::Threads dl rt m)
    add_custom_target(vplayer-dvd
            COMMAND "${CMAKE_COMMAND}" -E copy "${_vlc_contrib}/bin/fuseiso" "${_dvd_out}/bin/fuseiso"
            COMMAND "${WNK_NDK_PREFIX}strip" --strip-unneeded "${_dvd_out}/bin/fuseiso"
            COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/dvd/README.txt" "${_dvd_out}/README.txt"
            DEPENDS discfs
            BYPRODUCTS "${_dvd_out}/bin/fuseiso" "${_dvd_out}/README.txt"
            COMMENT "CD/DVD programs: ${_dvd_out}"
            VERBATIM)
    set(VPLAYER_DVD_DIRS "${_dvd_out}")
elseif (WNK_WEBOS)
    message(WARNING "vplayer: no CD/DVD programs (missing ${_dvd_missing}: make contribs); building without them")
endif ()

# Fonts (Inter and the Fallback-* ones from Noto, OFL: assets/fonts/OFL.txt; Ubuntu, UFL:
# assets/fonts/UFL.txt) and the SVG icons live in
# fonts/ and icons/ next to the executable, on the host and in the ipk. scripts/ (usb-mount.sh, default-player.sh and
# survival-mode.sh, run as root through Homebrew Channel: root_usb.hpp, default_player.hpp, pip.hpp) goes into the ipk only, as
# does dvd/ (above).
set(VPLAYER_FONT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
set(VPLAYER_SCRIPT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/scripts")
set(VPLAYER_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons")
set(VPLAYER_SPLASH "${CMAKE_CURRENT_SOURCE_DIR}/splash.png")
# fonts/ is made again each time: a font taken out of assets/fonts leaves the host's list too (the ipk's
# stage starts empty anyway).
add_custom_command(TARGET vplayer POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE_DIR:vplayer>/fonts"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${VPLAYER_FONT_DIR}" "$<TARGET_FILE_DIR:vplayer>/fonts"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${VPLAYER_ICON_DIR}" "$<TARGET_FILE_DIR:vplayer>/icons"
        VERBATIM)

set(VPLAYER_APPID com.sostk.vplayer)
set(VPLAYER_TITLE "Pylon")
set(VPLAYER_VERSION 0.2.4)
target_compile_definitions(vplayer PRIVATE VPLAYER_VERSION="${VPLAYER_VERSION}")  # shown by a click on the mark
# Named in the package's licenses/SOURCE.txt: where this build's corresponding source is published
# (-DVPLAYER_SOURCE_URL=... for another release).
if (NOT VPLAYER_SOURCE_URL)
    set(VPLAYER_SOURCE_URL "https://github.com/etix-git/vplayer-mod/blob/v${VPLAYER_VERSION}/docs/SOURCES.md")
endif ()
# VLC's licence texts, next to the executable as vlc-licenses/ (only with libVLC in the package).
set(VPLAYER_VLC_LICENSE_DIRS)
if (VPLAYER_LIBVLC_PACKAGE_DIRS)
    set(VPLAYER_VLC_LICENSE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/vlc-licenses")
endif ()
set(VPLAYER_VENDOR "sostk")
set(VPLAYER_ICON_COLOR "#e85d04")
set(VPLAYER_PERMISSIONS database.operation securitykey.operation)

# The launch splash (tools/make-icons.py): black, the logo in the middle. The app does not draw it: while a
# player another app started opens and after it closes, it shows a plain black screen (ui/theme.hpp
# SplashCover). The kit's wnk_add_webos_package has no splash option: this appinfo.json is
# the kit's (cmake/appinfo.json.in, same fields) plus "splashBackground", and goes in as an EXTRA_FILE,
# which the kit stages after its own appinfo.json, so it replaces that. Check both when KIT_REF moves.
list(TRANSFORM VPLAYER_PERMISSIONS PREPEND "\"" OUTPUT_VARIABLE _vplayer_perms)
list(TRANSFORM _vplayer_perms APPEND "\"")
list(JOIN _vplayer_perms ", " _vplayer_perms)
set(VPLAYER_APPINFO "${CMAKE_CURRENT_BINARY_DIR}/appinfo/appinfo.json")
file(GENERATE OUTPUT "${VPLAYER_APPINFO}" CONTENT "{
    \"id\": \"${VPLAYER_APPID}\",
    \"version\": \"${VPLAYER_VERSION}\",
    \"vendor\": \"${VPLAYER_VENDOR}\",
    \"type\": \"native\",
    \"main\": \"$<TARGET_FILE_NAME:vplayer>\",
    \"title\": \"${VPLAYER_TITLE}\",
    \"icon\": \"icon.png\",
    \"largeIcon\": \"largeIcon.png\",
    \"iconColor\": \"${VPLAYER_ICON_COLOR}\",
    \"splashBackground\": \"splash.png\",
    \"requiredPermissions\": [${_vplayer_perms}]
}
")

wnk_add_webos_package(
        TARGET vplayer
        APPID ${VPLAYER_APPID}
        TITLE "${VPLAYER_TITLE}"
        VERSION ${VPLAYER_VERSION}
        VENDOR "${VPLAYER_VENDOR}"
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.png"
        LARGE_ICON "${CMAKE_CURRENT_SOURCE_DIR}/largeIcon.png"
        ICON_COLOR "${VPLAYER_ICON_COLOR}"
        EXPECTED_NEEDED "${CMAKE_CURRENT_SOURCE_DIR}/expected-needed.txt"
        REQUIRED_PERMISSIONS ${VPLAYER_PERMISSIONS}
        EXTRA_FILES "${VPLAYER_SPLASH}" "${VPLAYER_APPINFO}"
        SOURCE_URL "${VPLAYER_SOURCE_URL}"
        EXTRA_DIRS "${VPLAYER_FONT_DIR}" "${VPLAYER_ICON_DIR}" "${VPLAYER_SCRIPT_DIR}" ${VPLAYER_LIBVLC_PACKAGE_DIRS} ${VPLAYER_VLC_LICENSE_DIRS}
                   ${VPLAYER_DVD_DIRS})
if (TARGET vplayer-dvd)
    add_dependencies(vplayer-ipk vplayer-dvd)  # dvd/ is made at build time, before it is staged
endif ()

# Host: the player opens (demo engine), shows its first frame and closes with Back: the first hides the
# controls, the next two leave (one asks for the other; "onClose": "back": back to Pylon's screens, not
# out of the app as after another app's launch), and two more at the home screen quit.
wnk_add_app_test(NAME e2e.vplayer.player_opens TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,Escape,wait@300,Escape,wait@300,Escape,wait@300,Escape,Escape" PASS "first frame shown")
# A launch with a list ("queue", as Lampa's plugin gives a series' episodes): the player opens on
# "play" in it, the list its queue (previous/next, the next one played on).
wnk_add_app_test(NAME e2e.vplayer.launch_queue TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/B.mkv\",\"queue\":[{\"url\":\"/nonexistent/A.mkv\",\"title\":\"A\"},{\"url\":\"/nonexistent/B.mkv\",\"title\":\"B\"}],\"group\":\"Show\",\"onClose\":\"back\"}"
        KEYS "wait@1500,Escape,wait@300,Escape,wait@300,Escape,wait@300,Escape,Escape" PASS "open 2/2: ")
# The TV's own player's parameters ({"payload": [...]}, Lampa's "WebOS" player, the TV's DLNA
# renderer): the files in it as the queue, "startIndex" the one that plays.
wnk_add_app_test(NAME e2e.vplayer.launch_payload TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"startIndex\":1,\"payload\":[{\"fullPath\":\"/nonexistent/A.mkv\",\"mediaType\":\"VIDEO\"},{\"fullPath\":\"/nonexistent/B.mkv\",\"fileName\":\"B.mkv\",\"mediaType\":\"VIDEO\",\"lastPlayPosition\":-1}],\"onClose\":\"back\"}"
        KEYS "wait@1500,Escape,wait@300,Escape,wait@300,Escape,wait@300,Escape,Escape" PASS "payload, 2 files[^~]*open 2/2: ")
# A player started by launch parameters (another app, as Lampa's plugin does): Back twice (after the
# first, which hides the controls) quits the app, after the playback is released and the history stored.
wnk_add_app_test(NAME e2e.vplayer.launch_back_quits TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\"}"
        KEYS "wait@1500,Escape,wait@300,Escape,wait@300,Escape,wait@1500"
        PASS "asking for a second Back[^~]*player closed .launched by another app.: quitting")
# With the controls hidden, one Back only asks for a second one (a toast): the player stays.
wnk_add_app_test(NAME e2e.vplayer.back_once_asks TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\"}"
        KEYS "wait@1500,Escape,wait@300,Escape,wait@300" PASS "asking for a second Back" FAIL "player closed")
# Turned off in the panel's Player tab (Back button, the row after Tabs): after the panel and the
# controls, the first Back closes the player.
wnk_add_app_test(NAME e2e.vplayer.back_once_closes TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Return,wait@300,Escape,wait@300,Escape,wait@300,Escape,wait@500"
        PASS "player: double Back off[^~]*controls hidden by Back[^~]*player closed" FAIL "asking for a second Back")
# The first Back with the controls showing only hides them: the player stays.
wnk_add_app_test(NAME e2e.vplayer.back_hides_controls TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\"}"
        KEYS "wait@1500,Escape,wait@300" PASS "player controls hidden by Back" FAIL "player closed")
# Such a launch shows a black screen, not Pylon's home, until the player opens.
wnk_add_app_test(NAME e2e.vplayer.launch_cover TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500" PASS "launch cover lifted: player")
# The controls: Up from the play button goes to the seek bar, Up again hides them.
wnk_add_app_test(NAME e2e.vplayer.player_up_hides TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,Up,Up,wait@300" PASS "player controls hidden by Up")
# The panel's Player tab (the control bar's look) opens by launch parameter.
wnk_add_app_test(NAME e2e.vplayer.panel_player_tab TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000" PASS "panel tab player")
# The Info tab keeps the focus on its row while its numbers are brought up to date every second (it was
# rebuilt, the focus flickering): Down from Name to the next row, then two of those seconds.
wnk_add_app_test(NAME e2e.vplayer.info_keeps_focus TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"info\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,wait@2500" PASS "focus player.info.1" FAIL "focus player.info.1[^~]*focus player.info.1")
# The subtitles' look on that tab: Down past the bar's six rows, Size and Font to Colour, Right picks the
# next colour (White → Silver), applied to the playing file at once.
wnk_add_app_test(NAME e2e.vplayer.subtitle_look TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Down,Down,Down,Right,wait@300" PASS "subtitle look: colour C0C0C0")
# Their font, below Size: Right from Pylon Default to Roboto Condensed, stored and given to the playing
# file at once.
wnk_add_app_test(NAME e2e.vplayer.subtitle_font TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Down,Down,Right,wait@300"
        PASS "subtitles: font Pylon Default[^~]*subtitles: font Roboto Condensed .[^)]*RobotoCondensed-Regular.ttf")
# The bar behind that tab shows for its own rows and fades out on the subtitles' (Down six times:
# Distance, Hide after, Skip buttons, Play button colour, the bar's Size, then the subtitles' Size), to
# come back on them (Up: the bar's Size again).
wnk_add_app_test(NAME e2e.vplayer.bar_preview_fades TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Down,wait@500,Up,wait@500"
        PASS "control bar behind the panel: hidden[^~]*control bar behind the panel: shown")
# Only the bar's rows show it: Up from Opacity to the tabs fades it out.
wnk_add_app_test(NAME e2e.vplayer.bar_preview_not_on_tabs TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Up,wait@500"
        PASS "control bar behind the panel: shown[^~]*control bar behind the panel: hidden")
# The clock, off by default: Down past the bar's 6 and the subtitles' 11 rows to Show, OK turns it
# on; Down to Corner, Right picks the next one (Top right → Bottom left). Applied at once.
wnk_add_app_test(NAME e2e.vplayer.clock_look TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Down,Return,wait@300,Down,Right,wait@300"
        PASS "clock look: on, corner top-right[^~]*clock look: on, corner bottom-left")
# It starts from the stored defaults: the look a previous run stored is removed first.
if (WNK_HOST)
    add_test(NAME e2e.vplayer.clock_look.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.clock_look")
    set_tests_properties(e2e.vplayer.clock_look.reset PROPERTIES FIXTURES_SETUP vplayer_clock_fresh)
    set_tests_properties(e2e.vplayer.clock_look PROPERTIES FIXTURES_REQUIRED vplayer_clock_fresh)
endif ()
# How long the bar stays: Down twice to Hide after, Left three times (4 → 1 s), Back closes the panel;
# the bar hides a second later (with the default 4 s it would still show when the script ends).
wnk_add_app_test(NAME e2e.vplayer.bar_hide_after TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Left,Left,Left,Escape,wait@1500" PASS "player controls hidden by idle")
# From the default: the time a previous run stored is removed first.
if (WNK_HOST)
    add_test(NAME e2e.vplayer.bar_hide_after.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.bar_hide_after")
    set_tests_properties(e2e.vplayer.bar_hide_after.reset PROPERTIES FIXTURES_SETUP vplayer_bar_hide_fresh)
    set_tests_properties(e2e.vplayer.bar_hide_after PROPERTIES FIXTURES_REQUIRED vplayer_bar_hide_fresh)
endif ()
# The bar's size: Down five times to Size, Left picks the one before (100 % → 90 %), applied at once.
wnk_add_app_test(NAME e2e.vplayer.bar_size TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Down,Left,wait@300" PASS "control bar size: 90 %")
# The −10 s / +10 s buttons, hidden by default: Down three times to Skip buttons, OK shows them.
wnk_add_app_test(NAME e2e.vplayer.skip_buttons_toggle TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Return,wait@300" PASS "skip buttons: on")
# From the default: the choice a previous run stored is removed first.
if (WNK_HOST)
    add_test(NAME e2e.vplayer.skip_buttons_toggle.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.skip_buttons_toggle")
    set_tests_properties(e2e.vplayer.skip_buttons_toggle.reset PROPERTIES FIXTURES_SETUP vplayer_skip_fresh)
    set_tests_properties(e2e.vplayer.skip_buttons_toggle PROPERTIES FIXTURES_REQUIRED vplayer_skip_fresh)
endif ()
# The play button's colour, white by default: Down four times to it, Right picks the theme's accent.
wnk_add_app_test(NAME e2e.vplayer.play_colour TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"panel\":\"player\",\"onClose\":\"back\"}"
        KEYS "wait@3000,Down,Down,Down,Down,Right,wait@300" PASS "play button colour: 2")
# From the default: the colour a previous run stored is removed first.
if (WNK_HOST)
    add_test(NAME e2e.vplayer.play_colour.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.play_colour")
    set_tests_properties(e2e.vplayer.play_colour.reset PROPERTIES FIXTURES_SETUP vplayer_play_colour_fresh)
    set_tests_properties(e2e.vplayer.play_colour PROPERTIES FIXTURES_REQUIRED vplayer_play_colour_fresh)
endif ()
# One file: previous/next are off and the skip buttons hidden (their default), so play is the leftmost
# button; Left from it stays there
# (the hidden controls' catcher in the top-left corner took it, and the ring flew to the corner).
wnk_add_app_test(NAME e2e.vplayer.left_edge_keeps_focus TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,Left,Left,wait@300" PASS "first frame shown" FAIL "focus player.catcher")
# The pointer moving over the picture brings the hidden controls back.
wnk_add_app_test(NAME e2e.vplayer.pointer_shows_controls TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,Escape,wait@500,move@960:540,wait@300"
        PASS "player controls hidden by Back[^~]*player controls shown by the pointer")
# A click on the seek bar (logical 219..1704 at y 873 with the default bar) goes to that place.
wnk_add_app_test(NAME e2e.vplayer.seek_bar_click TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,move@960:873,wait@200,click@960:873,wait@300" PASS "seek bar: clicked at (49|50) %")
# Back with the pointer resting on play: the fading controls do not take the focus back from the catcher
# (they did within the same frame, so the log saw no change and the ring stayed on play).
wnk_add_app_test(NAME e2e.vplayer.hidden_bar_keeps_catcher TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@1500,move@960:954,wait@300,Escape,wait@500"
        PASS "player controls hidden by Back[^~]*focus player.catcher" FAIL "focus player.catcher[^~]*focus player.play")
# Browse: Green switches the folder to the list view, Yellow sorts it newest first.
wnk_add_app_test(NAME e2e.vplayer.browse_view_sort TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"browse\":\"${CMAKE_CURRENT_SOURCE_DIR}/assets/icons\"}"
        KEYS "wait@1500,F2,wait@200,F3,wait@300" PASS "browse view list sort newest")
# Browse: OK on a picture opens the viewer, the folder's pictures its list; Right shows the next one,
# Back returns to the folder.
wnk_add_app_test(NAME e2e.vplayer.image_opens TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"browse\":\"${CMAKE_CURRENT_SOURCE_DIR}/assets/icons\"}"
        KEYS "wait@1500,Return,wait@800,Right,wait@800,Escape,wait@300"
        PASS "image viewer: open 1/[0-9]+: [^~]*image viewer: open 2/[0-9]+: [^~]*image viewer: closed")
# The TV's own player's parameters with a photo (the USB manager, a DLNA renderer): the picture viewer.
wnk_add_app_test(NAME e2e.vplayer.launch_payload_photo TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"payload\":[{\"fullPath\":\"${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/audio.svg\",\"mediaType\":\"PHOTO\"}],\"onClose\":\"back\"}"
        KEYS "wait@2000,Escape,wait@300,Escape,Escape"
        PASS "payload, 1 pictures[^~]*image viewer: open 1/1: " FAIL "first frame shown")
# Without "onClose": "back", leaving the viewer quits, back to the app that sent the photo.
wnk_add_app_test(NAME e2e.vplayer.launch_payload_photo_quits TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"payload\":[{\"fullPath\":\"${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/audio.svg\",\"mediaType\":\"PHOTO\"}]}"
        KEYS "wait@1500,Escape,wait@1500" PASS "image viewer: closed[^~]*launched by another app.: quitting")
# It starts from the stored defaults (grid, by name): the views a previous run stored are removed first.
if (WNK_HOST)
    add_test(NAME e2e.vplayer.browse_view_sort.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.browse_view_sort")
    set_tests_properties(e2e.vplayer.browse_view_sort.reset PROPERTIES FIXTURES_SETUP vplayer_browse_fresh)
    set_tests_properties(e2e.vplayer.browse_view_sort PROPERTIES FIXTURES_REQUIRED vplayer_browse_fresh)
endif ()
# Where toasts show: Settings (the rail's last item), Right into Appearance, Down past Language and
# Theme to Notification position, Right picks Bottom centre; stored, and copied for the next start.
# Settings shows the main screen's clock too (it covers the main screen): Down to the Clock section,
# Right into it, Right turns the clock on (Off → White), and it shows on the Settings screen at once.
wnk_add_app_test(NAME e2e.vplayer.settings_clock TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Down,Down,Down,Down,wait@200,Right,wait@200,Right,wait@300"
        PASS "settings clock shown")
# Right on "About Pylon" (the link under the sections) stays put: it opened the About dialog, as OK does.
# Its Close button is unnamed (focus #<id>).
wnk_add_app_test(NAME e2e.vplayer.about_right_stays TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Down,Down,Down,Down,Down,Down,Down,wait@200,Right,wait@500"
        PASS "focus settings.link.0" FAIL "focus settings.link.0[^~]*focus #")
# An empty Videos or Music tab (the host has no drives) keeps the focus on the rail when opened: it went
# to the header's view button.
wnk_add_app_test(NAME e2e.vplayer.videos_empty_keeps_rail TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1000,Left,wait@200,Down,Return,wait@800"
        PASS "focus nav.videos" FAIL "focus videos.view")
wnk_add_app_test(NAME e2e.vplayer.music_empty_keeps_rail TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1000,Left,wait@200,Down,Down,Return,wait@800"
        PASS "focus nav.music" FAIL "focus music.view")
wnk_add_app_test(NAME e2e.vplayer.toast_place TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1000,Left,wait@200,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@900,Right,Down,Down,Down,Down,Down,Down,Down,Right,wait@300"
        PASS "toast place: default[^~]*toast place: bottom-centre from the next start .copied.")
# From the default: the place a previous run stored (and its copy) is removed first. The copy goes to
# the test's own folder too (XDG_CACHE_HOME), not the shared one the other runs start from.
if (WNK_HOST)
    set_property(TEST e2e.vplayer.toast_place APPEND PROPERTY
            ENVIRONMENT "XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.toast_place/cache")
    add_test(NAME e2e.vplayer.toast_place.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.toast_place")
    set_tests_properties(e2e.vplayer.toast_place.reset PROPERTIES FIXTURES_SETUP vplayer_toast_fresh)
    set_tests_properties(e2e.vplayer.toast_place PROPERTIES FIXTURES_REQUIRED vplayer_toast_fresh)
endif ()

# The focus's colour, white and solid by default: Settings → Appearance, Down five times to Focus colour, Right
# picks the next one (silver), then Down and Right make it 10 % transparent; each shown at once and copied
# for the next start. Its copy goes to the test's own folder.
wnk_add_app_test(NAME e2e.vplayer.focus_colour TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Right,wait@200,Down,Down,Down,Down,Down,Right,wait@300,Down,Right,wait@300"
        PASS "focus colour white, 0 % transparent[^~]*focus colour set to silver, 0 % transparent .copied for the next start.[^~]*focus colour set to silver, 10 % transparent .copied")
if (WNK_HOST)
    set_property(TEST e2e.vplayer.focus_colour APPEND PROPERTY
            ENVIRONMENT "XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.focus_colour/cache")
    add_test(NAME e2e.vplayer.focus_colour.reset
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/test-data/e2e.vplayer.focus_colour")
    set_tests_properties(e2e.vplayer.focus_colour.reset PROPERTIES FIXTURES_SETUP vplayer_focus_fresh)
    set_tests_properties(e2e.vplayer.focus_colour PROPERTIES FIXTURES_REQUIRED vplayer_focus_fresh)
endif ()

# The look (Settings → Appearance, under Theme): Solid background off, the next text colour, the Font
# screen with Pylon Default (Inter) in use. Each copy goes to the test's own folder.
wnk_add_app_test(NAME e2e.vplayer.solid_background TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Right,wait@200,Down,Down,Return,wait@300"
        PASS "text colour white, solid background[^~]*background accents .copied for the next start.")
wnk_add_app_test(NAME e2e.vplayer.text_colour TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Right,wait@200,Down,Down,Down,Right,wait@300"
        PASS "text colour warm .copied for the next start.")
wnk_add_app_test(NAME e2e.vplayer.font_screen TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Right,wait@200,Down,Down,Down,Down,Return,wait@1500"
        PASS "fonts: [0-9]+ families[^~]*focus fonts.default")
# A file opens with the subtitles' font: Pylon Default unless one was chosen.
wnk_add_app_test(NAME e2e.vplayer.subtitle_font_default TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"play\":\"/nonexistent/Demo.mkv\",\"onClose\":\"back\"}"
        KEYS "wait@2000" PASS "subtitles: font Pylon Default .[^)]*Inter-SemiBold.ttf . [^)]*Inter-ExtraBold.ttf.")
# Starts from copies made for them: the accents and a text colour; a font by an absolute path (as the
# TV's are), which climbs out of the app's folder (kit_font_path); a font whose trial a start that died
# left behind, which Inter replaces.
set(_vplayer_fx "${CMAKE_CURRENT_BINARY_DIR}/test-fixtures")
file(WRITE "${_vplayer_fx}/look_accents/com.sostk.vplayer/prefs/background" "accents\n")
file(WRITE "${_vplayer_fx}/look_accents/com.sostk.vplayer/prefs/text-colour" "cream\n")
file(WRITE "${_vplayer_fx}/font_absolute/com.sostk.vplayer/prefs/font"
        "${VPLAYER_FONT_DIR}/Inter-Regular.ttf|${VPLAYER_FONT_DIR}/Inter-SemiBold.ttf\n")
file(WRITE "${_vplayer_fx}/font_trial/com.sostk.vplayer/prefs/font" "fonts/Inter-Regular.ttf|fonts/Inter-SemiBold.ttf\n")
file(WRITE "${_vplayer_fx}/font_trial/com.sostk.vplayer/prefs/font-trial" "fonts/Inter-Regular.ttf|fonts/Inter-SemiBold.ttf\n")
wnk_add_app_test(NAME e2e.vplayer.look_accents TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1200,Escape,Escape"
        PASS "text cream: [0-9]+ icons written[^~]*text colour cream, accents background[^~]*backdrop 320x180 made in")
wnk_add_app_test(NAME e2e.vplayer.font_absolute TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1000,Escape,Escape"
        PASS "font Inter .[^)]*/Inter-Regular.ttf[^~]*home ready")
wnk_add_app_test(NAME e2e.vplayer.font_trial TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@1000,Escape,Escape"
        PASS "font Inter left out: the last start with it did not get through")
# Settings → Clean start → Reset all settings, confirmed: what this test's own store and folders hold goes
# (a theme's copy here), and Pylon quits by itself.
file(WRITE "${_vplayer_fx}/reset_all/com.sostk.vplayer/prefs/theme" "midnight\n")
wnk_add_app_test(NAME e2e.vplayer.reset_all TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"settings\":true}"
        KEYS "wait@1000,Down,Down,Down,Down,Down,Down,wait@300,Right,wait@300,Return,wait@500,Return,wait@9000,wait@10"
        PASS "reset: everything, as after install[^~]*reset: [0-9]+ stored entries and [1-9][0-9]* files removed[^~]*reset: quitting")
if (WNK_HOST)
    # Its own copies' folder, emptied before each run (and filled from its fixture, when it has one).
    function(vplayer_own_cache name)
        set(_dir "${CMAKE_CURRENT_BINARY_DIR}/test-data/${name}")
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "XDG_CACHE_HOME=${_dir}/cache")
        add_test(NAME ${name}.reset COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_dir}")
        set_tests_properties(${name}.reset PROPERTIES FIXTURES_SETUP ${name}.fresh)
        set(_need ${name}.fresh)
        if (ARGC GREATER 1)
            add_test(NAME ${name}.seed COMMAND "${CMAKE_COMMAND}" -E copy_directory "${ARGV1}" "${_dir}/cache")
            set_tests_properties(${name}.seed PROPERTIES FIXTURES_SETUP ${name}.seeded FIXTURES_REQUIRED ${name}.fresh)
            set(_need "${name}.fresh;${name}.seeded")
        endif ()
        set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED "${_need}")
    endfunction()
    vplayer_own_cache(e2e.vplayer.solid_background)
    vplayer_own_cache(e2e.vplayer.text_colour)
    vplayer_own_cache(e2e.vplayer.font_screen)
    vplayer_own_cache(e2e.vplayer.subtitle_font)
    vplayer_own_cache(e2e.vplayer.back_once_closes)
    vplayer_own_cache(e2e.vplayer.look_accents "${_vplayer_fx}/look_accents")
    vplayer_own_cache(e2e.vplayer.font_absolute "${_vplayer_fx}/font_absolute")
    vplayer_own_cache(e2e.vplayer.font_trial "${_vplayer_fx}/font_trial")
    vplayer_own_cache(e2e.vplayer.reset_all "${_vplayer_fx}/reset_all")
endif ()

# Host unit tests (the kit's tiny harness): pure parts of the player.
if (NOT WNK_WEBOS)
    add_executable(test_subtitle_text tests/test_subtitle_text.cpp player/subtitle_text.cpp subtitle_encoding.cpp subtitle_look.cpp
                   clock_look.cpp)
    target_link_libraries(test_subtitle_text PRIVATE vplayer_tr)
    target_include_directories(test_subtitle_text PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_subtitle_text PRIVATE wnk_media wnk_media_ui)
    target_compile_definitions(test_subtitle_text PRIVATE VPLAYER_TEST_FONT="${VPLAYER_FONT_DIR}/Inter-SemiBold.ttf")
    add_test(NAME unit.vplayer.subtitle_text COMMAND test_subtitle_text)
    add_executable(test_subtitle_bitmap tests/test_subtitle_bitmap.cpp player/subtitle_bitmap.cpp)
    target_link_libraries(test_subtitle_bitmap PRIVATE vplayer_tr)
    target_include_directories(test_subtitle_bitmap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_subtitle_bitmap PRIVATE wnk_media)
    add_test(NAME unit.vplayer.subtitle_bitmap COMMAND test_subtitle_bitmap)
    add_executable(test_fallback_fonts tests/test_fallback_fonts.cpp player/fallback_fonts.cpp)
    target_include_directories(test_fallback_fonts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_fallback_fonts PRIVATE wnk_media)
    target_compile_definitions(test_fallback_fonts PRIVATE VPLAYER_TEST_FONT_DIR="${VPLAYER_FONT_DIR}")
    add_test(NAME unit.vplayer.fallback_fonts COMMAND test_fallback_fonts)
    add_executable(test_dovi_detect tests/test_dovi_detect.cpp player/dovi_detect.cpp player/ebml.cpp)
    target_link_libraries(test_dovi_detect PRIVATE vplayer_tr)
    target_include_directories(test_dovi_detect PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_dovi_detect PRIVATE wnk_media)
    add_test(NAME unit.vplayer.dovi_detect COMMAND test_dovi_detect)
    add_executable(test_pip tests/test_pip.cpp pip.cpp)
    target_include_directories(test_pip PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_pip SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")  # nlohmann/json.hpp
    target_link_libraries(test_pip PRIVATE wnk_core)
    add_test(NAME unit.vplayer.pip COMMAND test_pip)
    add_executable(test_network tests/test_network.cpp network.cpp vlc_engine.cpp kit_compat/image_kinds.cpp)
    target_link_libraries(test_network PRIVATE vplayer_tr)
    target_include_directories(test_network PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_network SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_network PRIVATE wnk_media wnk_platform wnk_storage wnk_async)
    add_test(NAME unit.vplayer.network COMMAND test_network)
    add_executable(test_history tests/test_history.cpp history.cpp)
    target_link_libraries(test_history PRIVATE vplayer_tr)
    target_include_directories(test_history PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_history SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_history PRIVATE wnk_storage wnk_async)
    add_test(NAME unit.vplayer.history COMMAND test_history)
    add_executable(test_mkv_attachments tests/test_mkv_attachments.cpp player/mkv_attachments.cpp player/ebml.cpp)
    target_link_libraries(test_mkv_attachments PRIVATE vplayer_tr)
    target_include_directories(test_mkv_attachments PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_mkv_attachments PRIVATE wnk_media)
    add_test(NAME unit.vplayer.mkv_attachments COMMAND test_mkv_attachments)
    add_executable(test_playlist tests/test_playlist.cpp playlist.cpp)
    target_link_libraries(test_playlist PRIVATE vplayer_tr)
    target_include_directories(test_playlist PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_playlist SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_playlist PRIVATE wnk_media)
    add_test(NAME unit.vplayer.playlist COMMAND test_playlist)
    add_executable(test_video_library tests/test_video_library.cpp video_library.cpp library.cpp)
    target_link_libraries(test_video_library PRIVATE vplayer_tr)
    target_include_directories(test_video_library PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_video_library PRIVATE wnk_platform wnk_media)
    add_test(NAME unit.vplayer.video_library COMMAND test_video_library)
    add_executable(test_text_subtitles tests/test_text_subtitles.cpp player/text_subtitles.cpp)
    target_include_directories(test_text_subtitles PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    add_test(NAME unit.vplayer.text_subtitles COMMAND test_text_subtitles)
    add_executable(test_play_queue tests/test_play_queue.cpp play_queue.cpp)
    target_include_directories(test_play_queue PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_play_queue PRIVATE wnk_platform)
    add_test(NAME unit.vplayer.play_queue COMMAND test_play_queue)
    add_executable(test_music tests/test_music.cpp music.cpp)
    target_link_libraries(test_music PRIVATE vplayer_tr)
    target_include_directories(test_music PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_music PRIVATE wnk_platform)
    target_include_directories(test_music SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    add_test(NAME unit.vplayer.music COMMAND test_music)
    add_executable(test_library tests/test_library.cpp library.cpp)
    target_link_libraries(test_library PRIVATE vplayer_tr)
    target_include_directories(test_library PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_library PRIVATE wnk_platform wnk_media)  # wnk_media: player/playback.hpp
    add_test(NAME unit.vplayer.library COMMAND test_library)
    add_executable(test_root_usb tests/test_root_usb.cpp root_usb.cpp default_player.cpp library.cpp)
    target_link_libraries(test_root_usb PRIVATE vplayer_tr)
    target_include_directories(test_root_usb PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_root_usb SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_root_usb PRIVATE wnk_app wnk_media)
    add_test(NAME unit.vplayer.root_usb COMMAND test_root_usb)
    # search.cpp's matcher only; the screen needs the whole app.
    add_executable(test_search tests/test_search.cpp search.cpp library.cpp network.cpp history.cpp app_settings.cpp subtitle_look.cpp clock_look.cpp ui/theme.cpp ui/palette.cpp ui/backdrop.cpp prefs_copy.cpp kit_compat/image_kinds.cpp kit_compat/image_fade.cpp kit_compat/ui_private.cpp)
    target_link_libraries(test_search PRIVATE vplayer_tr)
    target_include_directories(test_search PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_search SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_search PRIVATE wnk_app wnk_media)
    add_test(NAME unit.vplayer.search COMMAND test_search)
    add_executable(test_settings tests/test_settings.cpp app_settings.cpp subtitle_look.cpp clock_look.cpp toast_place.cpp prefs_copy.cpp)
    target_link_libraries(test_settings PRIVATE vplayer_tr)
    target_include_directories(test_settings PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_settings SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_settings PRIVATE wnk_app wnk_media)
    add_test(NAME unit.vplayer.settings COMMAND test_settings)
    add_executable(test_fit tests/test_fit.cpp ui/fit.cpp)
    target_include_directories(test_fit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    add_test(NAME unit.vplayer.fit COMMAND test_fit)
    add_executable(test_theme tests/test_theme.cpp ui/palette.cpp prefs_copy.cpp)
    target_link_libraries(test_theme PRIVATE vplayer_tr)
    target_include_directories(test_theme PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    add_test(NAME unit.vplayer.theme COMMAND test_theme)
    add_executable(test_backdrop tests/test_backdrop.cpp ui/backdrop.cpp ui/palette.cpp prefs_copy.cpp)
    target_link_libraries(test_backdrop PRIVATE vplayer_tr)
    target_include_directories(test_backdrop PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    add_test(NAME unit.vplayer.backdrop COMMAND test_backdrop)
    add_executable(test_font_catalog tests/test_font_catalog.cpp font_catalog.cpp prefs_copy.cpp)
    target_include_directories(test_font_catalog PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_font_catalog PRIVATE wnk_render)
    target_compile_definitions(test_font_catalog PRIVATE VPLAYER_TEST_FONT_DIR="${VPLAYER_FONT_DIR}")
    add_test(NAME unit.vplayer.font_catalog COMMAND test_font_catalog)
    add_executable(test_clock tests/test_clock.cpp clock_look.cpp)
    target_link_libraries(test_clock PRIVATE vplayer_tr)
    target_include_directories(test_clock PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    add_test(NAME unit.vplayer.clock COMMAND test_clock)
    add_executable(test_opensubtitles tests/test_opensubtitles.cpp opensubtitles.cpp)
    target_link_libraries(test_opensubtitles PRIVATE vplayer_tr)
    target_include_directories(test_opensubtitles PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_opensubtitles SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_opensubtitles PRIVATE wnk_app wnk_media wnk_net)
    add_test(NAME unit.vplayer.opensubtitles COMMAND test_opensubtitles)
    add_executable(test_thumbnails tests/test_thumbnails.cpp thumbnails.cpp bounded_cache.cpp vlc_still.cpp)
    target_link_libraries(test_thumbnails PRIVATE vplayer_tr)
    target_include_directories(test_thumbnails PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_thumbnails PRIVATE wnk_media wnk_platform wnk_async wnk_image)
    add_test(NAME unit.vplayer.thumbnails COMMAND test_thumbnails)
    # The picture viewer's parts: the bounded cache folder, the routes, and the kit_compat layer (its
    # canaries fail on a kit that closed a gap: kit_compat/kit_compat.hpp).
    add_executable(test_bounded_cache tests/test_bounded_cache.cpp bounded_cache.cpp)
    target_include_directories(test_bounded_cache PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_bounded_cache PRIVATE wnk_logging)
    add_test(NAME unit.vplayer.bounded_cache COMMAND test_bounded_cache)
    add_executable(test_images tests/test_images.cpp images.cpp bounded_cache.cpp still_encode.cpp
            kit_compat/image_kinds.cpp kit_compat/exif.cpp kit_compat/jpeg_prepare.cpp)
    target_include_directories(test_images PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_images SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_images PRIVATE wnk_image wnk_platform)
    add_test(NAME unit.vplayer.images COMMAND test_images)
    add_executable(test_kit_compat tests/test_kit_compat.cpp still_encode.cpp
            kit_compat/image_kinds.cpp kit_compat/exif.cpp kit_compat/jpeg_prepare.cpp kit_compat/image_fade.cpp
            kit_compat/ui_private.cpp kit_compat/key_filter.cpp kit_compat/dialog_buttons.cpp ui/fit.cpp
            player/fonted_subtitle_view.cpp)
    target_include_directories(test_kit_compat PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_include_directories(test_kit_compat SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
    target_link_libraries(test_kit_compat PRIVATE wnk_image wnk_platform wnk_ui wnk_input_sdl wnk_media_ui)
    add_test(NAME unit.vplayer.kit_compat COMMAND test_kit_compat)
    add_executable(test_teletext tests/test_teletext.cpp player/teletext.cpp)
    target_link_libraries(test_teletext PRIVATE vplayer_tr)
    target_include_directories(test_teletext PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_teletext PRIVATE wnk_media)
    add_test(NAME unit.vplayer.teletext COMMAND test_teletext)
    add_executable(test_cea608 tests/test_cea608.cpp player/cea608.cpp player/cea708.cpp)
    target_link_libraries(test_cea608 PRIVATE vplayer_tr)
    target_include_directories(test_cea608 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_cea608 PRIVATE wnk_media)
    add_test(NAME unit.vplayer.cea608 COMMAND test_cea608)
    add_executable(test_i18n tests/test_i18n.cpp)
    target_include_directories(test_i18n PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_i18n PRIVATE vplayer_tr)
    add_test(NAME unit.vplayer.i18n COMMAND test_i18n)
    # The catalogs against the code's strings: stale keys, {placeholders} and plural forms
    # (untranslated strings are listed, not failed: they show in English).
    find_package(Python3 COMPONENTS Interpreter)
    if (Python3_Interpreter_FOUND)
        add_test(NAME lint.vplayer.i18n COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/i18n-check.py")
    endif ()
    add_executable(test_cea708 tests/test_cea708.cpp player/cea708.cpp player/cea608.cpp)
    target_link_libraries(test_cea708 PRIVATE vplayer_tr)
    target_include_directories(test_cea708 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_kit}/tests/unit")
    target_link_libraries(test_cea708 PRIVATE wnk_media)
    add_test(NAME unit.vplayer.cea708 COMMAND test_cea708)
endif ()

# The UI language from the launch parameters (as from the TV's settings): the embedded Russian catalog.
wnk_add_app_test(NAME e2e.vplayer.locale_ru TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"wnkLocale\":\"ru-RU\"}"
        KEYS "wait@800,Escape,Escape" PASS "ui language ru[^~]*home ready")
# Host smoke test: the Video page scans for drives and reports, then Back twice at the root quits.
wnk_add_app_test(NAME e2e.vplayer.starts_and_quits TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@800,Escape,Escape" PASS "home ready")
# Core dumps are off unless a launch asks for them ({"coreDump": true}, a crash to look into).
wnk_add_app_test(NAME e2e.vplayer.core_dumps_off TARGET vplayer PREFIX APP_VPLAYER
        KEYS "wait@800,Escape,Escape" PASS "core dumps: off[^~]*home ready" FAIL "core dumps: on")
wnk_add_app_test(NAME e2e.vplayer.core_dumps_on TARGET vplayer PREFIX APP_VPLAYER
        ARGS "{\"coreDump\":true}"
        KEYS "wait@800,Escape,Escape" PASS "core dumps: on[^~]*home ready" FAIL "core dumps: on .failed")
