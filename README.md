# Pylon: libVLC for LG webOS

Pylon (code name VPlayer, app id `com.sostk.vplayer`) is a native LG webOS app that brings VLC's playback engine (libVLC 3.0.24) to the TV: a remote-driven
UI on [webos-native-app-kit](https://github.com/Native-Webos/webos-native-app-kit), with the TV's hardware decoder
for 4K/HDR and VLC's software decoders for everything else.

Not affiliated with VideoLAN. "VLC" is a VideoLAN trademark.

## About this fork

This is a modified version of [Native-Webos/vplayer](https://github.com/Native-Webos/vplayer), kept by
etix-git on the `mod/etix` branch, changed since November 2026. It adds a list view and sorting by
date, subtitle and control bar styling, a clock in the player, Magic Remote pointer support on the
player controls and hints for USB drives the TV did not share; the commit log has the details. It is
not made, endorsed or supported by the original authors.

It keeps the app id `com.sostk.vplayer`, so it installs over the original Pylon and keeps its
settings; installing or updating the original (also from the Homebrew Channel) replaces it again.

Like the original, it is free software under GPL-3.0-or-later (see [Licence](#licence)).

- Design and evidence: [docs/RESEARCH.md](docs/RESEARCH.md)
- Plan and status: [docs/ROADMAP.md](docs/ROADMAP.md)
- A USB drive the TV does not share with apps: [docs/USB-DRIVES.md](docs/USB-DRIVES.md)
- The source of a release, VLC and the kit included: [docs/SOURCES.md](docs/SOURCES.md)

## What it does

**Playing**

- Everything VLC 3.0.24 plays, through VLC's own demuxers and decoders
- The TV's hardware decoder for H.264, HEVC, VP9 and AV1 up to 4K, with HDR10 and Dolby Vision
  (profiles 8.1 and 7); anything the TV refuses falls back to VLC's decoders on its own
- Audio passed to the TV as it is (AC-3, E-AC-3), re-encoded to AC-3, or always decoded to PCM
- DVD images and `VIDEO_TS` folders with their menus, driven by the remote
- Seeking, jump to time, chapters and titles, speed from 0.25× to 4× with the pitch kept, frame by
  frame, A-B repeat, repeat, sleep timer, bookmarks, and resume with "Continue watching"

**Sources**

- USB drives, with thumbnails, search and "Recently added". A drive the TV did not share with apps
  is named on Home and in Browse; on a rooted TV a script makes it visible
  ([docs/USB-DRIVES.md](docs/USB-DRIVES.md))
- SMB 2/3 shares with sign-in (saved, encrypted where the TV can), DLNA servers found on the
  network, NFS, FTP and SFTP
- Folders in a grid or a list, sorted by name or by date (newest or oldest first): file dates on USB,
  SMB, NFS, SFTP and FTP servers that list with MLSD, the server's dates on DLNA
- HTTP(S) and HLS streams, and M3U, PLS and XSPF playlists, IPTV lists with groups and channel logos
- Your own playlists, and a music view with albums, covers and shuffle

**Subtitles and captions**

- SubRip, styled ASS/SSA with attached fonts, WebVTT, MP4 text, PGS, DVD and DVB pictures, teletext
  subtitles, and CEA-608 and CEA-708 closed captions
- Subtitle files beside the video, locally or on a share, and downloads from OpenSubtitles with
  your own API key
- Delay, size, colour and a background box

**Audio and picture**

- Audio track and delay, equalizer (presets and your own bands), volume boost to 200 %, normalise,
  wider stereo, compressor, spatializer, pitch shift, and visualisations for music
- Aspect ratio, zoom and crop; rotate, mirror, deinterlace, picture adjustments and snapshots when
  VLC draws the picture

**On the TV**

- Every action with the remote's arrows, OK and Back (no colour keys needed); the pointer works too
- Tested on an LG OLED65C1 (webOS 6.5.3), see [docs/TV-TEST-PLAN.md](docs/TV-TEST-PLAN.md); the
  package loads on webOS 5.3 to 11.2

## Screenshots

| | |
|---|---|
| ![Home](app/packaging/screenshots/home.jpg)<br>Home | ![Playback](app/packaging/screenshots/player.jpg)<br>Playback |
| ![Audio: tracks, delay and effects](app/packaging/screenshots/audio-panel.jpg)<br>Audio: tracks, delay and effects | ![Picture: aspect, crop, zoom, rotate](app/packaging/screenshots/picture-panel.jpg)<br>Picture: aspect, crop, zoom, rotate |
| ![A USB folder](app/packaging/screenshots/browse.jpg)<br>A USB folder | ![Music](app/packaging/screenshots/music.jpg)<br>Music |
| ![Network shares and streams](app/packaging/screenshots/network.jpg)<br>Network shares and streams | ![Settings](app/packaging/screenshots/settings.jpg)<br>Settings |

## Layout

| Path | What |
|---|---|
| `app/` | The webOS app (C++17, kit app shell). Created with the kit's `tools/new-app.py`. |
| `libvlc/` | Cross-build of VLC 3.0.24 contribs + libvlc + plugins, inside Docker. |
| `libvlc/patches/` | Our patches to VLC 3.0.24 and its contribs (applied by `libvlc/build.sh`). |
| `modules/` | Our own VLC modules: `wnk_bridge` (streams to the TV decoder), `wnk_keystore` (saved sign-ins). |
| `third_party/` | VLC source and the kit, fetched by `make` (not committed). |
| `build/` | All build output (not committed). |

## Build

Needs only Docker (and make). The build image (`libvlc/Dockerfile`) carries the webosbrew NDK
(GCC 12.2), cmake, Rust, webosbrew's package checks and ares-cli-rs. The kit and VLC are fetched
into `third_party/`, packages land in `dist/`, libVLC and logs in `build/`. App builds live in the
Docker volume `vplayer-app-build`, the registered TV in `vplayer-home`.

Under WSL with the sources on a Windows drive, make `build/` a symlink to a Linux folder
(`ln -s ~/lab/tv/vplayer/build build`): a Windows drive is slow and stamps files with the Windows
clock, which meson rejects as clock skew. libVLC takes several GB there.

```sh
make help                   # the targets
make test                   # host build + tests
make ipk                    # libVLC (first time: ~1 h of contribs) + the app → dist/
make tv-add TV=10.0.0.5     # once: register the Developer Mode TV …
make tv-key                 # … and fetch its key (passphrase from the Developer Mode app)
make tv-add TV=10.0.0.5 TV_USER=root   # or, instead, a rooted TV: SSH on 22, asks for root's password
make deploy                 # ipk + install + launch
```

The TV is registered as `tv` (`TV_NAME=` for another name; `make tv-list`, `make tv-remove TV_NAME=…`).

`KIT=/path/to/webos-native-app-kit` builds against a local kit checkout instead of the pinned one
(`KIT_REF`); `ARES_DEVICE=name` picks the TV. Underneath, the Makefile runs `libvlc/build.sh
image|contribs|vlc|modules` (which needs only Docker itself) and `app/build.sh host|webos|install|launch`
inside the image.

## Trying it

- On the desktop: `make run` opens the app in a window (arrows, Enter = OK, Escape = Back).
- Screenshots without a TV: `make shots [OUT=build/shots] [SAMPLE=folder] [VIDEO=file]` saves the
  main screens as PNG (offscreen host build, scripted remote keys: `app/tools/host-shots.sh`). The
  sample folder appears as an extra drive through `VPLAYER_EXTRA_ROOT`; `VIDEO`, in a folder with
  other videos, adds the player's panel tabs (`app/tools/player-shots.sh`). The host build has no
  libVLC: the player shows a test pattern.
- On the TV, open a folder directly: `ares-launch -d tv com.sostk.vplayer -p '{"browse":"/tmp/usb/sda/sda1"}'`.

## Releases and the Homebrew Channel

Each release on GitHub carries the `.ipk` and `com.sostk.vplayer.manifest.json`, made from it by
`app/tools/make-manifest.py IPK TAG OUT.json`. The Homebrew Channel registration
(`app/packaging/com.sostk.vplayer.yml`) points at the newest full release's manifest, so a release
must not be marked as a pre-release to reach the channel. Listing icons: `app/packaging/icon160.png`
and `icon320.png` (`app/tools/make-icons.py`).

A release of this fork (the tag must be `v` + `VPLAYER_VERSION` from `app/CMakeLists.txt`):

```sh
make ipk
make manifest TAG=vX.Y.Z REPO=https://github.com/etix-git/vplayer-mod
```

Attach `dist/com.sostk.vplayer_X.Y.Z_arm.ipk` and `dist/com.sostk.vplayer.manifest.json` to the
release. The source is not attached: [docs/SOURCES.md](docs/SOURCES.md) says where each part is
(the tag, the kit's pinned commit, VLC's tag, the `contribs-vlc-3.0.24` release with every contrib
tarball) and `make full-sources` fetches all of it. The package names that page as its source
(`licenses/SOURCE.txt`, `VPLAYER_SOURCE_URL` in `app/CMakeLists.txt`) and carries VLC's licence texts
(`vlc-licenses/`, from `app/packaging/vlc-licenses/`). The Homebrew Channel registration points at the
original repository, so the fork's releases do not reach the channel.

## Licence

GPL-3.0-or-later (the kit is GPL-3.0+; libVLC is LGPL-2.1+, VLC modules GPL-2.0+/LGPL).
