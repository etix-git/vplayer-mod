> **This is a fork.** [etix-git/vplayer-mod](https://github.com/etix-git/vplayer-mod) is a modified
> version of [Native-Webos/vplayer](https://github.com/Native-Webos/vplayer) (Pylon), kept on the
> `mod/etix` branch. It is not made, endorsed or supported by the original authors.
>
> It keeps the app id `com.sostk.vplayer`: it installs over the original Pylon and keeps its settings,
> history and saved shares; installing or updating the original (also from the Homebrew Channel)
> replaces it again. Packages: [Releases](https://github.com/etix-git/vplayer-mod/releases).
>
> What it adds:
>
> - folders as a grid or a list, sorted by name or by date (newest or oldest first)
> - subtitle look (size, colour, outline, background, position) and control bar look (opacity,
>   distance from the edge, "Hide after") in the player's panel
> - a clock in the player and, separately, on the app's own screens
> - colour themes (Settings → Appearance → Theme) and the UI in Russian, Ukrainian, Serbian, German,
>   French and Spanish
> - the seek bar's time in a balloon, optional −10 s / +10 s buttons
> - Magic Remote: the pointer brings the hidden controls back, a click on the seek bar seeks there
> - the picture viewer: Down shows a panel with previous, play/pause and next; play starts a
>   slideshow, a picture every 2 to 60 s (Settings → Playback → "Slideshow interval"), round and round
> - another app can start the player with a list: `{"play": url, "queue": [{"url": …, "title": …}, …],
>   "group": "…"}` (Lampa's [Vplayer plugin](https://github.com/etix-git/lampa-plugins) passes a
>   series' episodes on TorrServer), so previous/next work and the next episode plays on by itself
> - on a rooted TV, Settings → ROOT → "Open Pylon instead of the TV's Media Player" runs the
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
> - USB drives the TV did not share with apps: named on Home and in Browse, and opened as root through
>   the Homebrew Channel on a rooted TV ([docs/USB-DRIVES.md](docs/USB-DRIVES.md))
> - a USB CD/DVD drive on a rooted TV, which itself reads no disc: the same setting mounts data
>   discs (UDF, ISO 9660), DVD-Video (CSS decrypted) and audio CDs (a WAV file per track) through
>   the TV's FUSE ([docs/USB-DRIVES.md](docs/USB-DRIVES.md#cddvd-drives))
>
> Building it needs only Docker and make: `make help` lists the targets, `make test` runs the tests,
> `make ipk` builds the package into `dist/`, `make manifest TAG=vX.Y.Z` writes its Homebrew Channel
> manifest. `make full-sources` fetches the whole source into `third_party/`: the kit from
> [our fork](https://github.com/etix-git/webos-native-app-kit), VLC and its contribs from VideoLAN
> ([docs/SOURCES.md](docs/SOURCES.md)).
>
> Below is the original project's README, unchanged. Its build steps predate the `Makefile` above.

---

# Pylon: libVLC for LG webOS

Pylon (code name VPlayer, app id `com.sostk.vplayer`) is a native LG webOS app that brings VLC's playback engine (libVLC 3.0.24) to the TV: a remote-driven
UI on [webos-native-app-kit](https://github.com/Native-Webos/webos-native-app-kit), with the TV's hardware decoder
for 4K/HDR and VLC's software decoders for everything else.

Not affiliated with VideoLAN. "VLC" is a VideoLAN trademark.

- Design and evidence: [docs/RESEARCH.md](docs/RESEARCH.md)
- Plan and status: [docs/ROADMAP.md](docs/ROADMAP.md)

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

- USB drives, with thumbnails, search and "Recently added"
- SMB 2/3 shares with sign-in (saved, encrypted where the TV can), DLNA servers found on the
  network, FTP and SFTP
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
| `third_party/` | VLC source checkout (not committed). |
| `build/` | All build output (not committed). |

## Build

Needs: Docker, the webosbrew NDK at `~/webos-ndk/arm-webos-linux-gnueabi_sdk-buildroot` (or
`WEBOS_NDK=…`), and the kit at `../native-webos/webos-native-app-kit` (or `WNK_KIT_DIR=…`).

```sh
libvlc/build.sh image       # once
libvlc/build.sh contribs    # ~1 h the first time
libvlc/build.sh vlc         # → build/libvlc/stage/usr/lib/{libvlc.so*,libvlccore.so*,vlc/plugins}

cd app
./build.sh                  # host build + smoke test
./build.sh webos            # ipk
./build.sh install && ./build.sh launch
```

## Trying it

- Desktop screenshots: `app/tools/host-shots.sh OUT_DIR [SAMPLE_FOLDER]` (the sample folder appears
  as an extra drive through `VPLAYER_EXTRA_ROOT`).
- On the TV, open a folder directly: `ares-launch -d tv com.sostk.vplayer -p '{"browse":"/tmp/usb/sda/sda1"}'`.

## Releases and the Homebrew Channel

Each release on GitHub carries the `.ipk` and `com.sostk.vplayer.manifest.json`, made from it by
`app/tools/make-manifest.py IPK TAG OUT.json`. The Homebrew Channel registration
(`app/packaging/com.sostk.vplayer.yml`) points at the newest full release's manifest, so a release
must not be marked as a pre-release to reach the channel. Listing icons: `app/packaging/icon160.png`
and `icon320.png` (`app/tools/make-icons.py`).

## Licence

GPL-3.0-or-later (the kit is GPL-3.0+; libVLC is LGPL-2.1+, VLC modules GPL-2.0+/LGPL).
