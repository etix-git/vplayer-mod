> **This is a fork.** [etix-git/vplayer-mod](https://github.com/etix-git/vplayer-mod) is a modified
> version of [Native-Webos/vplayer](https://github.com/Native-Webos/vplayer) (Pylon), kept on the
> `mod/etix` branch. It is not made, endorsed or supported by the original authors.
>
> It keeps the app id `com.sostk.vplayer`: it installs over the original Pylon and keeps its settings,
> history and saved shares; installing or updating the original (also from the Homebrew Channel)
> replaces it again. Packages: [Releases](https://github.com/etix-git/vplayer-mod/releases).
>
> ![Pylon (mod) on the TV: Home in three themes, Settings, Network, the player and its panel, picture in picture over another app, survival mode in Settings → Root](docs/preview.gif)
>
> What it adds:
>
> - the picture viewer: Down shows a panel with previous, play/pause and next; play starts a
>   slideshow, a picture every 2 to 60 s (Settings → Playback → "Slideshow interval"), round and round
> - another app can start the player with a list: `{"play": url, "queue": [{"url": …, "title": …}, …],
>   "group": "…"}` (Lampa's [Vplayer plugin](https://github.com/etix-git/lampa-plugins) passes a
>   series' episodes on TorrServer), so previous/next work and the next episode plays on by itself
> - on a rooted TV, Settings → Root → "Open Pylon instead of the TV's Media Player" runs the
>   package's `scripts/default-player.sh` as root: the installed Pylon answers to Media
>   Player's ID (a read-only overlay with only `appinfo.json` on top), and Homebrew Channel turns it
>   on again at every TV start (a link in its `init.d`, to the same script).
>   It then plays what the TV's player gets, `{"payload": [{"fullPath": …, "lastPlayPosition": …}]}`:
>   Lampa's "WebOS" player, DLNA casting to the TV, the TV's USB files. Under that ID it keeps
>   Pylon's own settings, history and playlists (the script lets the ID into Pylon's DB8 kind), and
>   "Share USB drives with root" works there too.
>   Switching it off removes the link and the overlay. Either way the TV's app manager (SAM)
>   restarts and closes every open app, Pylon too: a toast says so first, and Pylon does not open
>   again by itself
> - core dumps are off (a crash left hundreds of MB in the app's folder); `{"coreDump": true}`
>   turns them on for one run
> - no debug lines in the event log on the TV (one for every key); `{"debugLog": true}` turns them
>   on for one run
> - a USB CD/DVD drive on a rooted TV, which itself reads no disc: "Share USB drives with root"
>   mounts data discs (UDF, ISO 9660), DVD-Video (CSS decrypted) and audio CDs (a WAV file per
>   track) through the TV's FUSE ([docs/USB-DRIVES.md](docs/USB-DRIVES.md#cddvd-drives))
> - the control bar's opacity (40 to 100 %, the player panel → Player → "Opacity"), which the picture
>   viewer's panel follows too, and its size (50 to 100 %, the same tab → "Size")
> - the focus colour (Settings → Appearance → "Focus colour"): white as before or one of 23 others,
>   and its transparency (0 to 90 %), in the player too; shown at once
> - the focus ring and lists move twice as fast (the kit's animation springs, set from the app)
> - where notifications show (Settings → Appearance → "Notification position"): above the player's
>   controls as before, or 24 px from the screen's edges at the bottom or top, centred, left or right;
>   from the next start
> - dialogs over a see-through scrim, as in 0.1.x: the video or picture shows dimmed behind a list
>   opened from the player's panel
> - picture in picture: the control bar's button puts the video in a corner over other apps, and the
>   rest of the screen and the remote go to the app below. The pointer shows buttons in the box:
>   whole screen, close, and play while paused. The box pauses when another app starts its own video
>   or sound, and plays on once that app stops. Corner and size: the player panel → Video. It needs our SDL fork
>   ([etix-git/SDL-webOS](https://github.com/etix-git/SDL-webOS), branch `pylon`)
> - on a rooted TV, Settings → Root → "Survival mode" runs `scripts/survival-mode.sh`: the TV's memory
>   manager then closes other apps first, so starting another app does not close Pylon or its box.
>   The script puts Pylon's ID (and Media Player's, while Pylon replaces it) into a copy of
>   `/etc/palm/memorymanager-conf.json` mounted over the original until the TV restarts; Pylon runs
>   it again at its start
>
> `make full-sources` fetches the whole source into `third_party/`: the kit from
> [our fork](https://github.com/etix-git/webos-native-app-kit), VLC and its contribs from VideoLAN
> ([docs/SOURCES.md](docs/SOURCES.md)). `make manifest TAG=vX.Y.Z` writes the Homebrew Channel
> manifest.
>
> Below is the original project's README, unchanged.

---

# Pylon: libVLC for LG webOS

Pylon (code name VPlayer, app id `com.sostk.vplayer`) is a native LG webOS app that brings VLC's playback engine (libVLC 3.0.24) to the TV: a remote-driven
UI on [webos-native-app-kit](https://github.com/Native-Webos/webos-native-app-kit), with the TV's hardware decoder
for 4K/HDR and VLC's software decoders for everything else.

Not affiliated with VideoLAN. "VLC" is a VideoLAN trademark.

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
- A queue in the player: shuffle (and back to the order it had), play a file now or next, move
  files, take them out; "Play all" and "Shuffle" on any folder in Browse
- Home, or another app in front, pauses the video or music
- Music keeps playing while you browse: Back leaves the player, the song shows in the menu on the
  left (OK opens the player again), the remote's play keys pause it, and music files can join its
  queue from Browse ("Play next", "Add to the queue")

**Sources**

- USB drives, with thumbnails, search and "Recently added". A drive the TV did not share with apps
  is named on Home and in Browse; on a rooted TV a script makes it visible
  ([docs/USB-DRIVES.md](docs/USB-DRIVES.md))
- SMB 2/3 shares with sign-in (saved, encrypted where the TV can), DLNA servers found on the
  network, NFS, FTP and SFTP
- Folders in a grid or a list, sorted by name or by date (newest or oldest first): file dates on USB,
  SMB, NFS, SFTP and FTP servers that list with MLSD, the server's dates on DLNA
- HTTP(S) and HLS streams, and M3U, PLS and XSPF playlists, IPTV lists with groups and channel logos
- A Videos tab with every video on the drives, a series' episodes together as a show (by their
  names: "S01E02", "1x02"), and the next episode not watched first
- Watched marks and progress on videos in Videos, Browse and Home, set by playing or by hand
- Your own playlists, and a music view with albums, artists, genres (from the tags, read once and
  kept), every song by name, covers and shuffle

**Subtitles and captions**

- SubRip, styled ASS/SSA with attached fonts, WebVTT, MP4 text, PGS, DVD and DVB pictures, teletext
  subtitles, and CEA-608 and CEA-708 closed captions
- Teletext pages in recordings that carry them: turn the pages, enter a number, follow the coloured
  links (with VLC's decoders)
- Subtitle files beside the video, locally or on a share, and downloads from OpenSubtitles with
  your own API key
- Fonts for Arabic, Hebrew, Armenian, Georgian, the Indian scripts, Sinhala, Thai, Lao, Khmer,
  Myanmar, Tibetan, Ethiopic, Thaana, Chinese, Japanese and Korean come with the app, on both
  decoders; Arabic and Hebrew lines read right to left
- Delay, size, colour and a background box
- A second subtitle from an SRT, VTT or ASS file beside the video (on a drive or a share), at the top
  (or the bottom when the first is at the top), for two languages at once
- The text encoding of older subtitle files (Windows-1251, KOI8-R, GB18030 and 16 others); Automatic
  reads UTF-8, else the code page of the subtitle language

**Audio and picture**

- Audio track and delay, an audio track from another file (a dub, a commentary; with VLC's
  decoders), equalizer (presets and your own bands), volume boost to 200 %, stereo modes (mono,
  left or right only, reversed), normalise, wider stereo, compressor, spatializer, pitch shift,
  and visualisations for music
- Aspect ratio, zoom and crop; rotate, mirror, deinterlace, picture adjustments and snapshots when
  VLC draws the picture

**On the TV**

- Every action with the remote's arrows, OK and Back (no colour keys needed); the pointer works too
- Tested on an LG OLED65C1 (webOS 6.5.3), see [docs/TV-TEST-PLAN.md](docs/TV-TEST-PLAN.md); the
  package loads on webOS 5.3 to 11.2

## Compared with VLC

Pylon plays what VLC 3.0.24 plays and has VLC's player controls (see above). Against VLC for Android
TV and desktop VLC 3.0, it does not yet have:

- An embedded track as the second subtitle
- Remote access from a phone (file upload and control)
- SMB1 and NetBIOS names (VLC's libdsm does not build against the TV's glibc 2.12)
- With the TV's decoder: deinterlace and colour adjustments, speeds other than 1× where the TV's
  decoder does not allow them, some subtitle formats, audio from another file and teletext pages;
  the software decoder does all of these

Left out on purpose: casting to other devices, picture in picture, and desktop VLC's converting,
streaming out, recording and Lua extensions. Blu-ray menus are untested.

Pylon adds: Dolby Vision profile 7 on LG's decoder, a clock in the player, colour themes, a Home
screen for the TV, and the names of USB drives the TV did not share with apps.

## Screenshots

| | |
|---|---|
| ![Home](app/packaging/screenshots/home.jpg)<br>Home | ![Playback](app/packaging/screenshots/player.jpg)<br>Playback |
| ![Audio: tracks, delay and effects](app/packaging/screenshots/audio-panel.jpg)<br>Audio: tracks, delay and effects | ![Video: aspect, crop, zoom, rotate](app/packaging/screenshots/picture-panel.jpg)<br>Video: aspect, crop, zoom, rotate |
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
The first TV added is the default one; `make tv-default TV_NAME=…` picks another, `ARES_DEVICE=name` a TV for one
command.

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

A release (the tag must be `v` + `VPLAYER_VERSION` from `app/CMakeLists.txt`):

```sh
make ipk
make manifest TAG=vX.Y.Z
```

Attach `dist/com.sostk.vplayer_X.Y.Z_arm.ipk` and `dist/com.sostk.vplayer.manifest.json` to the
release. The source is not attached: [docs/SOURCES.md](docs/SOURCES.md) says where each part is
(the tag, the kit's pinned commit, VLC's tag, VLC's contrib tarballs) and `make full-sources`
fetches all of it. The package names that page as its source (`licenses/SOURCE.txt`,
`VPLAYER_SOURCE_URL` in `app/CMakeLists.txt`) and carries VLC's licence texts (`vlc-licenses/`,
from `app/packaging/vlc-licenses/`).

## Licence

GPL-3.0-or-later (the kit is GPL-3.0+; libVLC is LGPL-2.1+, VLC modules GPL-2.0+/LGPL).
