# VLC on LG webOS: research and architecture

Status: research + bootstrap, 2026-11-24. Claims are tagged **[src]** (read in source), **[dev]**
(measured on a TV, with model/release), **[kit]** (carried over from webos-native-app-kit's own
evidence in `docs/research/` and `docs/compatibility/records.json`), or **[plan]** (a decision,
not yet proven).

## 1. Goal

Bring the features of VLC media player to LG webOS TVs as a native app: open almost any file,
stream or network share, with a TV interface driven by the Magic Remote. VLC upstream has never
shipped for webOS. There is no official port and no libVLC build for it.

## 2. Platform facts that constrain the design

| Fact | Consequence |
|---|---|
| Native apps are one ELF in an `.ipk`, launched by SAM; Developer Mode TVs are not rooted **[kit]** | Everything libVLC needs (libvlc, libvlccore, ~300 plugins, lua scripts) ships inside the ipk. |
| Toolchain: webosbrew buildroot NDK, GCC 12.2, **glibc 2.12**, armv7-a NEON **softfp** **[src: `gcc -v`, sysroot `libc-2.12.2.so`]** | VLC 3.0.x builds against old glibc through its `compat/`; VLC 4 (unreleased) needs newer C11/threads, so it is not a fit today. |
| Firmware libraries change SONAME between webOS releases (FFmpeg, curl, AcbAPI deleted at 5.0) **[kit]** | VLC's own contribs are built static into libvlc/plugins. Only `libpulse.so.0`, `libasound.so.2`, `libEGL.so.1` and `libGLESv2.so.2` come from the TV, and each one is needed only by the single plugin that uses it. |
| 4K/HEVC/HDR/Dolby Vision decode is possible only in the TV's hardware decoder, reached through **Starfish** (`libplayerAPIs`, webOS ≥ 4 / 5+) or **NDL directmedia**. Both take *elementary streams* and draw on a video plane under the UI, with their own A/V clock **[kit, native-jelly `src/starfish.c`]** | VLC cannot use its usual decoder → picture → vout chain for these. VLC has to demux and the TV has to decode and present (§4). |
| The ARM CPU decodes 1080p H.264 in software at best, and cannot decode 4K HEVC **[plan; to be measured]** | A software path is a fallback for codecs the hardware lacks (MPEG-4 ASP, WMV, RealVideo, Theora, …), not the main path. |
| Audio: PulseAudio is on the TV; SDL audio goes through it **[kit]** | VLC's `pulse` aout works for the software path. On the hardware path, audio must go into the same Starfish/NDL pipeline as video for lip-sync (AC-3/E-AC-3 passthrough, AAC with ADTS, otherwise PCM or AC-3 re-encode) **[kit `media.hpp`]**. |
| UI: SDL2 (webOS port) + GLES2 on Wayland; the kit owns the window, GL context and main loop **[kit]** | VLC's Qt/skins interfaces are not used. The UI is written in C++ on the kit, against the libVLC C API. |

## 3. Why VLC 3.0.24 (not 4.0)

- 3.0.24 is the newest stable tag on code.videolan.org (checked 2026-11-24). 4.0 is still `4.0-dev`.
- VLC 3's `src/linux/dirs.c` finds its plugin directory relative to `libvlccore.so` through
  `/proc/self/maps` **[src]**, so the ipk can carry `lib/vlc/plugins` with no fixed install prefix.
- VLC 3 contribs cross-compile for "linux" hosts other than desktop distros. Android builds them the
  same way.
- Cost: VLC 3 has no `libvlc_video_set_output_callbacks` (GL rendering into the app's own context).
  The software path starts with `vmem` (a CPU copy). §5 P3 replaces it with a VLC 3 `vout_display`
  module that draws into the kit's context.

## 4. Architecture

```
 ┌──────────────────────── VPlayer (native app, webos-native-app-kit) ───────────────────────┐
 │ UI: browse (USB, SMB, UPnP/DLNA, NFS, SFTP, FTP, URL, IPTV m3u), playlists, history/resume, │
 │     player OSD, track / subtitle / delay / speed / aspect menus, settings                   │
 │                       │ libVLC C API (media, media_player, media_discoverer, media_list)    │
 ├───────────────────────┼─────────────────────────────────────────────────────────────────────┤
 │ libVLC 3.0.24: access (file, http(s), smb2, nfs, sftp, ftp, rtsp, upnp, bluray/dvd ISO …),   │
 │   demux (mkv, mp4, ts, avi, ogg, …), playlist parsers, lua, subtitle decoders, packetizers   │
 │            │                                              │                                  │
 │  HARDWARE PATH (default)                      SOFTWARE PATH (fallback)                       │
 │  sout module "wnk" (ours): ES blocks            VLC decoders (avcodec, dav1d, …)             │
 │   → kit PlaybackController                      → vout: vmem → GL texture in the kit's        │
 │   → Starfish / NDL backend (TV decoder,           context (later: our own vout_display)      │
 │     video plane, A/V sync, passthrough)         → aout: pulse                                 │
 │  unsupported audio: VLC transcodes in the      filters, deinterlace, equalizer, snapshots    │
 │   sout chain (PCM or AC-3)                     all work here                                 │
 └─────────────────────────────────────────────────────────────────────────────────────────────┘
```

**Hardware path design [plan].** VLC 3 already sends demuxed, packetized elementary streams to a
`sout_stream_t` (this is how its Chromecast renderer works: `modules/stream_out/chromecast`). Our
module receives `es_format_t` and `block_t` (PTS/DTS in µs, the same unit as the kit), converts
them to `wnk::media::Packet`, and feeds the kit's Starfish/NDL backend. The kit and native-jelly
have already solved the hard parts of those backends on device: HDR/DV metadata, seek, flush,
ADTS, and Feed backpressure. Backpressure works because VLC 3's decoder FIFO waits for a full sout
(`input_DecoderDecode(..., b_do_pace)`) **[src]**. Seek uses `sout_stream_t::pf_flush`. Track
switches are ES add/del. The open questions to answer on the TV first:
pause (VLC's input has no pause hook into sout; chromecast uses a demux-filter), position reporting
(the backend's presented time, not the demuxer's), and subtitle timing against the backend clock.

**Choosing a path [plan].** After `libvlc_media_parse`, the app compares the track codecs with the
backend's `BackendCaps`. If the video codec is hardware-decodable, it plays through
`--sout=#wnk` (with `transcode{acodec=…}` in front when the audio is not). Otherwise it plays
through the software path. The user can force either path per file.

## 5. VLC features on webOS

| VLC feature | webOS plan | Path |
|---|---|---|
| Play local files (USB drives) | kit `platform/` USB listing → `file://` | both |
| Network streams: HTTP(S), HLS/DASH (VLC adaptive), RTSP/RTP/UDP multicast, SRT, RIST | VLC access modules | both |
| Network shares: SMB (smb2/dsm), NFS, SFTP, FTP, UPnP/DLNA, mDNS | VLC services discovery + access | both |
| Containers: MKV, MP4, TS/M2TS, AVI, OGG, FLV, WMV/ASF, MOV, … | VLC demux | both |
| Video codecs: H.264, HEVC, VP9, AV1, MPEG-2 (+HDR10/HLG/DV) | TV hardware | HW |
| Other video codecs: MPEG-4 ASP, WMV/VC-1, Theora, RealVideo, ProRes, … | avcodec / dav1d | SW |
| Audio: AAC, AC-3, E-AC-3 (Atmos), MP3, Opus, PCM; DTS/TrueHD/FLAC/Vorbis/WMA | passthrough or transcode in sout; software path decodes everything | both |
| Subtitles: SRT, ASS/SSA (libass), PGS, DVB, DVD, WebVTT, TTML, teletext | VLC decodes; drawn by the app (kit `ass_renderer`, `subtitle_view`) on HW path, by VLC's SPU on SW | both |
| Subtitle/audio delay, track selection, external subtitle files | libVLC API | both (delay on HW path needs PTS shifting in the bridge) |
| Playback speed | SW: full; HW: depends on backend rate support | SW / partial HW |
| DVD / Blu-ray (ISO, folders), menus, chapters, titles | libdvdnav / libbluray (no AACS/BD-J) | SW for menus |
| Video filters, deinterlace, adjust, crop, zoom, aspect | SW: VLC filters; HW: aspect/crop through plane placement | SW (HW partial) |
| Audio equalizer, normalize, spatializer, stereo mode | VLC audio filters | SW (HW: when decoded to PCM) |
| Playlists (m3u, xspf, pls), repeat/shuffle, IPTV | libVLC media_list | both |
| Resume, history, bookmarks, A-B loop, sleep timer | app (DB8 via kit storage) | both |
| Snapshot, recording | VLC `scene`/sout duplicate | SW / later |
| Web interface / remote control (lua http) | VLC lua `http` intf, if the TV's network allows it | later |
| Qt / skins / desktop integration, v4l2, screen capture, LIRC, Chromecast sender | not applicable on a TV | — |

## 6. Risks

1. **Starfish/NDL behind a sout**: unproven. The first technical milestone (§7, P2) is to play one MKV
   through it, then pause, seek, and switch tracks.
2. **Software decode speed** on the TV CPU: measure early with `vlc --play-and-exit --vout=dummy`
   and `--codec=avcodec --avcodec-threads=4`.
3. **Package size**: libVLC with all plugins is about 60–100 MB unstripped. Strip, and drop plugins
   that are never used on a TV.
4. **Plugin cache** (`plugins.dat`): qemu cannot run the glibc 2.12 binaries (it segfaults in the
   build container). Plan: run `vlc-cache-gen` on the TV once and ship the file, or start without a
   cache (slower first start).
5. **Licensing**: libVLC is LGPL-2.1+, its modules are GPL-2.0+ or LGPL, and the kit is GPL-3.0+.
   The combined app is GPL-3.0-or-later and its full source must be published.
   **Trademark**: "VLC" and the cone are VideoLAN trademarks. The app must not use either as its
   name or icon without VideoLAN's permission. "VPlayer" is a placeholder; "powered by libVLC" is
   a factual description.

## 7. Prior art used

- `~/Desktop/native-webos/webos-native-app-kit`: app shell, UI, focus, input, packaging, and the
  Starfish/NDL backends, HDR/DV handling and firmware checks. Used by reference: VPlayer's `app/`
  was created with `tools/new-app.py`.
- `~/Desktop/native-jelly` (PlxNative lineage): Starfish + ACB/exported-window plane binding,
  verified on an OLED65C1 running webOS 6.5.3.
- moonlight-tv: SDL-webOS, NDL and Starfish usage.
- VLC Android (`vlc-android`): how a libVLC 3 app ships plugins and drives libVLC from a TV UI.

## 8. Build findings (2026-11-24)

What it took to cross-build VLC 3.0.24 with the webosbrew NDK. Each one is now handled in `libvlc/`.

| Problem | Fix |
|---|---|
| The NDK's `bin/` also contains buildroot *host* tools (perl without FindBin, a pkg-config that prefixes the sysroot) | `env.sh` puts the NDK at the end of PATH |
| libpng refuses `PNG_ARM_NEON=check` when the compiler already enables NEON | patch 0001: `on` for webOS |
| glibc 2.12's `<assert.h>` has no C11 `static_assert` (FFmpeg, postproc configure) | patch 0002: `-Dstatic_assert=_Static_assert` for those two |
| VLC checks for `ffsll` in `<strings.h>`; glibc 2.12 declares it in `<string.h>`, so VLC's own prototype clashes in C++ | `vlc_cv_replace_decl_ffsll=yes` |
| `luac` must run on the build machine | contribs' host `luac` (`build/libvlc/bin/arm-webos-linux-gnueabi-luac`, 32-bit bytecode) |
| libtool's C++ links use `-nostdlib … -lstdc++ -lgcc_s`, which defeats `-static-libstdc++`; firmware libstdc++ is too old for GCC 12 until webOS 11 (fw-lib-matrix) | rewrite libtool `postdeps` and the contribs' `.pc` files to the static archives |
| `libatomic.so.1` is missing on webOS 4.x; FFmpeg's `.pc` pulls it in, but ARMv7 does atomics inline | `--as-needed`, and the entry is removed from any file that imports no `__atomic_*` symbol (checked) |
| libtool RPATHs (`/usr/lib/vlc`, the NDK's lib dir) | patchelf: plugins `$ORIGIN/../..`, nothing else |
| qemu-arm segfaults on the glibc 2.12 binaries | no plugin cache at build time (generate it on the TV; see ROADMAP P0) |
| vpx contrib (its asm/rtcd generation) | not built: FFmpeg decodes VP8/VP9 |

## 9. First device run (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- libVLC 3.0.24 and all 317 plugins load; `vlc --list` shows 427 modules, none failing.
- PulseAudio: the `pulse` aout connects to `/var/run/pulse/native` and plays to sink `pcm_output`
  (lg115x). The other 9 sinks are null sinks.
- In the app: `libvlc_new` takes 370 ms without a plugin cache. Setting `VLC_PLUGIN_PATH` as well
  made VLC scan the plugins twice (502 ms, every module listed twice), so it is not set.
- The CPU offers 3 cores to apps (Cortex-A55, `CPU part 0xd05`). Software decode with `--vout=dummy
  --aout=dummy` (no picture output, so real playback costs more), 20 s synthetic clips (testsrc2 + noise):

| Clip | 1× | 2× | 4× |
|---|---|---|---|
| H.264 720p30, 5 Mbit/s | ok | ok | late |
| MPEG-4 ASP 720p30, 4 Mbit/s | ok | ok | ok (6 late) |
| H.264 1080p30, 10 Mbit/s | ok (1 late) | late | late |
| HEVC 1080p30, 6 Mbit/s | ok | late | late |

  Conclusion: the software path is good for ≤720p and legacy codecs. 1080p H.264/HEVC has no headroom
  even before drawing, so the hardware path (P2) is needed for anything 1080p and above.
- Pitfalls: the `vlc` CLI refuses root (run it as `nobody` via `su`); `luna-send` needs a pty
  (`script -qec "ares-shell --pty …"`); the screen capture service on webOS 6 is
  `luna://com.webos.service.capture/executeOneShot` (not `…tv.capture`).

## 10. First playback in the app (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- Path: libvlc video callbacks (I420) → FrameSink (three buffers) → GlView YUV shader. libVLC hands the
  callbacks the coded size (1280×738 for 1280×720 H.264); the visible size comes from the track.
- Works: H.264 720p MP4 and HEVC 1080p MKV play with sound through PulseAudio; letterboxing; sidecar
  SRT subtitles (after pointing `--freetype-font` at a bundled TTF); the screensaver is blocked while
  playing and released on close; libVLC stop runs on a worker.
- Problem: frames are dropped ("picture is too late", 17–50 ms late) on every file tried, including
  MPEG-4 ASP 720p that the CLI decodes at 4× real time. CPU stays at 110–170% of 400% (the TV has 4
  cores online; ares-shell's `nproc` said 3). Ruled out: audio (`:no-audio`), cgroup CPU quota (none,
  cpu.shares 1024, SCHED_OTHER), redrawing the UI at 60 Hz (now redrawn per video frame), decoder
  threads (1, 2, auto), direct rendering. Counts vary 80–500 between identical runs, which points at
  scheduling/timing rather than throughput. `--avcodec-fast --avcodec-skiploopfilter=1` are set but
  did not change it measurably.
- Debug hook: launch parameter `{"play": "<path>", "vlcOptions": [":option", ...]}` passes per-media
  options to libVLC.

### 10.1 Root cause of the lost pictures (2026-11-25)

Measured on the TV with `two-audio.mkv` (1080p25 H.264) on the software path: VLC showed ~50 pictures
per 5 s and lost ~72 ("picture is too late", 29/42/55/69 ms in a repeating ~93 ms cycle), at 160 %
CPU of 400 %. Ruled out on the TV, each changing nothing: `:avcodec-skiploopfilter=4` (decoding),
`:no-audio` (the clock), `:avcodec-threads=6`. The app's callbacks were cheap (VLC held the vmem
buffer 1.7 ms per picture).

VLC's debug log showed it: `A filter to adapt decoder I420 to display I420 is needed`. H.264 1080p
decodes into a 1920×1090 buffer with a 1920×1080 visible area; vmem (modules/video_output/vmem.c)
resets the display format's visible area to the whole buffer after the setup callback, so
`video_format_IsSimilar` fails and the vout inserts a converter: swscale stretching 1080 lines to
1090 on every picture, about 90 ms each on the TV's CPU.

Patch 0005 (libvlc/patches/vlc) keeps the decoder's visible area when the setup callback keeps its
buffer size (the app crops to the track's size already). Result: 125 pictures per 5 s, 0 lost,
the converter line gone, the picture cropped correctly.

## 11. Hardware path through libVLC (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- VLC's `smem` stream output passes compressed video, but not the codec setup, DTS, keyframe flags or
  flushes, and only raw audio: not enough to feed a hardware decoder. Our own stream output
  (`modules/wnk_bridge`, ~200 lines of C) passes all of that through a plain C sink whose address
  travels in the sout chain (`#wnk_bridge{sink=<address>}`).
- VLC 3 paces a sout by its decoder FIFO (`input_DecoderDecode(..., b_do_pace)` waits at 10 blocks), so a
  sink that blocks in send makes libVLC read only as fast as the TV consumes.
- The kit's PlaybackController drives the decoder unchanged: VlcSource is just another MediaSource.
  Starfish Load of a 4K HEVC stream took 2.3 s; HDR10 mastering metadata from VLC's es_format reached
  setHdrInfo. VLC's packetizers emit Annex-B with Annex-B extradata for H.264/HEVC from MP4/MKV.
- `:input-fast-seek` makes libVLC land on a keyframe; for a phone recording with long GOPs that was
  17 s before the target. Precise seeking needs feeding from the keyframe and hiding frames before the
  target (or a decoder that honours a decode-from time).
- Launch parameters for testing without a remote: `{"play": path, "at": seconds, "panel": tab,
  "decoder": "software"|"hardware", "vlcOptions": [...]}`.

## 12. Subtitles on the hardware path (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- With `:no-sout-spu` removed, VLC hands the selected subtitle stream to the sout like any other ES.
  Matroska marks every track default unless told otherwise, so VLC may start with the last one; the
  viewer's choice goes through `libvlc_video_set_spu`, which makes VLC add the new stream to the sout.
  Files beside the media are found by VLC itself (`sub-autodetect-file`), names with spaces included.
- What VLC's demuxers send (VLC 3.0.24): `subt` plain text (SubRip keeps `<i>`/`<font>` tags and
  `{\an8}`), `ssa ` the Matroska event form "ReadOrder,Layer,Style,..." with the script header as
  extradata (VLC's own subtitle file reader produces the same form), `tx3g` a 16-bit length then text
  then style boxes, `wvtt` ISO boxes (vttc → payl) for MP4 and for Matroska/WebM, which VLC repacks.
  The encoding is only declared when the demuxer knows it (Matroska: UTF-8); VLC's decoder falls back
  to Windows-1252 for invalid UTF-8, and so does `app/player/subtitle_text.cpp`.
- The kit's `PlaybackController::subtitles_now()` places cues on its estimated clock, which starts at
  the first packet fed: with Starfish that ran 0.7–0.9 s ahead of the picture. The snapshot's
  position comes from Starfish's FRAMEREADY (the presented PTS): cues placed at it were within one
  frame (measured with a burned-in timer and a cue every 200 ms). The delay slider is applied on top.
- ASS/SSA tracks are drawn by the kit's libass renderer from the script header (positions, colours,
  styles as authored); other text is laid out by the kit's subtitle view. SubRip's `{\an8}` is not
  honoured there (VLC's own renderer puts it at the top).
- Bitmap formats: the app decodes PGS (`bdpg`: PCS/PDS/ODS/END display sets, palettes and objects
  kept per epoch, empty compositions clear) and DVD subpictures (`spu `: 2-bit RLE in two fields,
  coloured through the palette the bridge passes since ABI 2) itself (`app/player/subtitle_bitmap.cpp`),
  and the kit's subtitle view scales them from their canvas. DVB and teletext are not decoded yet.
  A DVD stop dated 0xFFFF (ffmpeg writes it) means "until the next subpicture"; VLC's own renderer
  keeps such pictures for the full 745 s and stacks them, the app does not.
- The rooted TV accepts input events written to `/dev/input/event1` (the IR remote): `app/tools/tv-keys.sh`
  presses remote keys, which the app cannot tell from the real remote (Back is code 412).

## 13. Remote test pass on the hardware path (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

Driven with `app/tools/tv-keys.sh` (real remote events), on H.264 + AAC/AC-3 MKVs and 4K HEVC + TrueHD.

- Pause and resume: correct.
- Skips were broken: every ±10 s skip landed where the picture already was. Three causes, all fixed:
  1. VLC 3 converts the timestamps it gives a stream output to its playback clock (`DecoderPlaySout`
     → `DecoderFixTs`). That clock restarts at each seek, so after one, timestamps followed the wall
     clock instead of the media. Before any seek the app's rebasing (meant for MPEG-TS) hid it.
     Patch 0004 adds `--sout-stream-time` (no conversion; sending never waited on the clock anyway).
  2. Packets read before a seek are still on their way when it starts. VLC flushes each stream when
     its input seeks, on the stream's own thread after the old packets, so the source drops
     everything before that flush. VLC 3's `#transcode` did not pass flushes on: patch 0003.
  3. Matroska fast seek starts at an index point up to ~9 s before the target. The source keeps the
     newest video keyframe at or before the target with what follows, and hands it over once a packet
     reaches the target. Skips now land on the keyframe before the target (within 2 s on a 2 s GOP);
     the picture is back 80–260 ms after the key (1080p), ~600 ms for 4K HEVC.
- Audio track switch: the wrong track was taken. VLC 3 streams every ES by default (`sout-all` is on),
  so the source took whichever audio stream came first. It now accepts only the ids it selected,
  and `:no-sout-all` stops VLC reading (and transcoding) the others. AAC → AC-3 5.1 switch verified.
- Audio track switch back to a track played before was refused (75WOS625D, 2026-12-03: 1→2→3→4 fine,
  4→1 "audio stream 4 offered, 1 wanted"). VLC 3's `libvlc_media_duplicate` shares the original's
  input item, so every restart's `:audio-track-id=`, `:sout=`, `:sub-track-id=` and subtitle slaves
  piled up on it; `libvlc_media_add_option` skips an option the item already has, so the last *new*
  id won. Each restart now makes a new media from the URI (`VlcSource::new_media`).
- Speed: the kit's controller needs the source to time-stretch audio, which VlcSource does not, so
  the TV decoder path plays at 1× only; the panel and bar say so. A tempo filter in the `#transcode`
  chain would lift this.
- Colour keys (red Info, green Playback, yellow Subtitles, blue Audio) open their panel tabs.

## 14. Dolby Vision on the hardware path (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- VLC 3 neither parses the DV configuration record nor reports Dolby Vision. The app reads the record
  itself from local files (`app/player/dovi_detect.cpp`): Matroska's BlockAdditionMapping
  (BlockAddIDType `dvcC`/`dvvC`) of the first video track, or the `dvcC`/`dvvC` box of MP4's HEVC
  sample entry. Files without one (older remuxes) are recognised from their first keyframe: RPUs
  (UNSPEC62), an enhancement layer (UNSPEC63 or nuh_layer_id > 0); the base layer's transfer then
  gives the profile (PQ 8.1, HLG 8.4, else 5).
- The profile goes to the kit's Starfish backend, which declares it (`DolbyHdrInfo`, profileId) when
  the TV supports Dolby Vision. Profile 7 (dual layer) loses its enhancement layer and has its RPUs
  rewritten to 8.1 by the kit's libdovi on the way (`hevc_dovi_p7_to_p81`).
- On the TV: a generated 8.1 stream (x265 HDR10 + RPUs from the `dolby_vision` crate, no record) and
  the 4K TrueHD test file, which turned out to be a Profile 7 dual layer without a record: Starfish
  reports `"hdrType":"DolbyVision"`, the TV shows its Dolby Vision badge, 0 frames dropped, 0 RPUs
  dropped in conversion. Files with a record were tested on the host only (synthetic MKV/MP4).

## 15. Speed and chapters on the hardware path (OLED65C1PTB, webOS 6.5.3, 2026-11-24) [dev]

- Speed: at another speed VlcSource has VLC's `#transcode` decode the audio to stereo S16 and stretches
  it with the kit's TimeStretch (WSOLA, pitch kept), stamping the output in content time as the kit's
  FFmpeg source does; the controller reloads the decoder at that speed. 1.5x on 25 fps H.264: 187
  frames shown per 5 s (37.4 fps), 0 dropped. The controller refuses speeds that would feed more than
  60 fps (3x and 4x of 25 fps); the player then says so and shows the speed actually playing.
- Chapters: libVLC's player reads them (Matroska, MP4, DVD...) even when it only demuxes for the
  bridge. Choosing one goes through the controller's seek (the keyframe at or before its start).

## 16. Network, history and the remaining subtitle formats (host, 2026-11-24) [dev]

Built and tested on the host only (the TV run comes later):

- SMB: VLC 3.0.24's `smb2` module with libsmb2 (selected by hand in contribs.sh: off by default on
  Linux). libdsm (SMB1, NetBIOS discovery) does not build against glibc 2.12's headers (`struct
  timespec` defined twice); SMB1 is off by default on current Windows and NAS systems anyway.
- Network browsing is libVLC's: its LAN discoverers (UPnP, mDNS) give servers; parsing a location
  with `libvlc_media_parse_network | libvlc_media_do_interact` gives the folder as sub-items. Sign-in
  comes through `libvlc_dialog_set_callbacks` and is shown with the kit's text fields; "remember"
  stores it in libVLC's keystore (file_keystore is in the build).
- Dates for sorting network folders: VLC 3.0's directory accesses drop the modified time their
  libraries hand them (libsmb2's `smb2_mtime`, libnfs's READDIRPLUS `mtime`, libssh2's attributes,
  FTP's MLSD `modify` fact), and libVLC 3 has no call to read an item's info. Patch 0011 backports
  VLC 4.0's `libvlc_media_get_filestat` (`".stat"` info: `mtime`, `size`) with
  `vlc_readdir_helper_additem_ex` (VLC 4.0's additem with its created item); patch 0012 fills it in
  smb2, nfs, sftp, ftp (MLSD only: NLST gives names) and filesystem. DLNA keeps `dc:date` (the Date
  meta). On VLC 4 the app's call stays the same.
- Resume points and history: one JSON list in the kit's key/value store (DB8 on the TV, which needs
  `database.operation`), read on the engine's worker at start, written on workers with a generation
  check so an older save never overwrites a newer one.
- Fonts for styled ASS: Matroska attachments, read by the app (libVLC does not hand them out),
  from the Segment's first children or through the SeekHead (FFmpeg writes them at the end).
- DVB subtitles: decoded by the app like PGS and DVD. FFmpeg 6 ends full 8-bit lines with `00 F0`
  (one zero short of the end code); accepted. An FFmpeg-encoded stream decodes pixel-identical to
  the PGS it was made from.
- Software path: full-range 4:2:0 (J420, phones and cameras) is now taken as it is instead of
  having VLC convert its range with swscale for every picture, one suspect for §10's dropped frames;
  a 5-second log line (pictures handed over, longest gap, VLC's shown/lost/decoded) is there to find
  the rest on the TV.

## 17. USB drives the TV does not share with apps (OLED65C1PTB, webOS 6.5.3, 2026-11-27) [dev]

- A 1 TB exFAT hard disk showed in LG's own player but never in Pylon, whether plugged in while
  Pylon ran or before its first start after a reboot. Inside the jail `/tmp/usb/sda/sda1` was an
  empty folder.
- The Developer Mode jail (`/var/palm/jail/<app id>`, a chroot in the TV's own mount namespace) gets
  `/tmp` from `/etc/jail_native_devmode.conf` as `mount rw /tmp`: a plain, non-recursive bind of the
  TV's private tmpfs, so the drives mounted under `/tmp/usb` are not part of it. `mountusbdir` is
  commented out in that file; LG's WAP jail has `smount ro /tmp/usb` instead.
- The TV copies some partitions into the jails itself (an earlier FAT stick: `tfat`, `gid=5000`,
  `/dev/sda1 /var/palm/jail/<app>/tmp/usb/sda/sda1` in the TV's table) and not others (this disk:
  kernel `exfat`, `fmask=0022`, root only, in no jail). PDM's own mount options always carry
  `gid=5000,umask=0002`, so this mount looks like PDM's fallback. Which component makes the copies is
  inside LG's closed PDM and jailer and was not found.
- From the jail, `/proc/1/mounts` lists the TV's own mount table (`/proc` is the TV's, no `hidepid`),
  so the app can tell "plugged in but not shared" from "nothing plugged in": `tv_volumes()` and
  `unshared_volumes()` (app/library.hpp). Home, Browse and Music say so instead of "Plug in a USB
  drive", and log the TV's mount line for each such partition.
- Root can add the missing copy (`mount -o bind /tmp/usb/sda/sda1 /var/palm/jail/<app>/tmp/usb/sda/sda1`)
  and a running app sees it at once. The app has no root code; [USB-DRIVES.md](USB-DRIVES.md) has a
  one-pass script for rooted TVs that mounts the missing copies (every partition of every disk),
  run by hand after Pylon has started: the jail is built at the app's first start after boot, so at
  boot there is nothing to mount into yet.


## 18. Upstream code audit (0.2.1, 2026-12-26)

The app was read for leftovers and for layers that do nothing. This lists what sits in upstream's
0.2.1 code (cf8bf3c). The mod leaves it as it is, so that its diff over upstream stays small; each
item is a candidate for upstream. Nothing large turned up: the three engines behind `Playback`
(libVLC, the TV's decoder, the demo for host tests) each earn their place, every libVLC patch is
used, and the catalogues hold no unused strings. About 750 lines could go.

Bugs:

- On the software path the equalizer's "Large Hall" preset is not translated:
  `VlcPlayback::equalizer_presets` takes the names from libVLC (`"Large Hall"`), the catalogues have
  "Large hall". `equalizer_preset_labels()` already holds the list; the player's panel could use it
  for every engine, and the virtual could go.
- A dialog's buttons sit in one row at their natural widths, and a row wider than the panel runs off
  it. The mod breaks them into rows for its own dialogs (`vplayer::ui::show_dialog`,
  `ui/dialogs.hpp`); libVLC's questions (sign-in, certificates, `vlc_dialogs.cpp`) still call the
  kit's `Ui::show_dialog`.
- `vlc_engine.cpp` gives servers the user agent "Pylon/0.1 LibVLC" and the app version "0.1.0"; the
  app is 0.2.1 (`VPLAYER_VERSION` in CMakeLists.txt).

Lua:

- `vlc_engine.cpp` passes `--no-lua`, commented "playlist parsers still load". They do not: in VLC
  3.0.24 every Lua module returns at once when Lua is off (`Import_LuaPlaylist` in
  `modules/lua/demux.c`, and the meta, services discovery, interface and extension modules alike).
- Yet `libvlc/inside/vlc.sh` configures `--enable-lua` and needs the contribs' host `luac`, the
  package carries `lib/vlc/lua` (384 KB) and `share/vlc/lua` (676 KB), and `vlc_engine.cpp` sets
  `VLC_DATA_PATH` only for them.
- What they hold: playlist parsers that turn a site's page into its stream (Dailymotion, Vimeo,
  SoundCloud, Twitch, BBC and others; no YouTube in this build, and many of those sites have changed
  since); `cue.lua` (VLC 3.0.24 has no other CUE reader, and the kit does not list `.cue` files
  anyway); cover art from the internet (MusicBrainz, Last.fm, Google Images); VLC's web, telnet and
  CLI remote controls (never started in an embedded libVLC); the VLSub extension (Pylon has its own
  OpenSubtitles client); the Icecast and Jamendo directories.
- Either drop Lua from the build (about 1 MB less) or drop `--no-lua` (site parsers for Open URL;
  cover art would send names of the files out).

Start-up:

- The settings are read twice: blocking in `App::on_start` (`read_settings_checked`, for the UI
  language) and again on the engine's worker (`read_settings`). What covers the second read's delay
  could go with it: `settings_loaded_`, `early_changes_`, `Page::apply_view_prefs` and its five
  overrides, `MainScreen::apply_view_prefs`, the pages' `view_touched_`. The pages are made before
  the worker's result, so their constructors read the default view preferences.

The `Playback` interface (`player/playback.hpp`):

- `can_change_rate()` has had no override since 1d0944f (speed on the hardware path), so it is
  always true: the "1× · not with the TV decoder" row of the panel's speed section, its two strings
  and the checks in `PlayerScreen` are dead.
- `teletext_page()` and `set_equalizer()` have no callers. `shows_teletext_pages()` and
  `can_filter_video()` give `!video_plane()` in all three engines.
- `PlayerSettings` (`player_screen.hpp`) repeats the ten fields of `AudioEffects` and copies them back
  in `effects()`; an `AudioEffects` member would do.

Copies of one thing:

- Small text helpers: `lower()` (network, playlist, music, mkv_attachments, text_subtitles,
  player_screen), `trim()` (teletext, text_subtitles), a UTF-8 encoder (subtitle_text, teletext,
  cea608, cea708, subtitle_encoding), `valid_utf8`/`is_utf8`, `percent_decode`/
  `percent_decode_file_url`, `last_part`/`base`, "a JSON string or empty" (opensubtitles, root_usb),
  `fourcc()` three times, `fourcc_text()` twice. One small header would hold them.
- CEA-608/708: `cc608_pairs` and `cc708_pairs` serve the tests only (the app uses `cc_pairs`), the
  pair functions are declared in `cea708.hpp` but defined in `cea608.cpp`, and the cue throttle and
  the row trim are written three and two times.
- The five list pages (Browse, Videos, Music, Network, Playlists) build the same header,
  `ViewControls`, `ItemsView` and message label.
- `player_screen.cpp`: the track list is built three times alike, four effect toggles could use the
  member-pointer `slider` already there, the subtitle outline rows repeat the clock's, and "the main
  film is the longest title that is not a menu" is worked out twice.
- `read_with_vlc` (`player/vlc_vars.cpp`, one caller) does what the mod's `vlc_fetch`
  (`vlc_still.cpp`) does, which can also be cancelled.
- `thumbnail_name` hand-rolls FNV-1a, as the mod's `cache_name` (`bounded_cache.hpp`) does.
  `Thumbnails::alive_` (a `shared_ptr<bool>`) is what the kit's `wnk::async::Lifetime` does.

Dead code: `PlaceholderPage`; `ItemsView::is_list` and `active_view`;
`ViewControls::dates_available`; `ScreenClock::text`; `NavRail::current`; `col::crumb` (set, never
read); `PlayerScreen::in_background` and `teletext_open`; `PlayHistory::load`;
`VlcSource::audio_path_text`; `FrameSink::generation_` (written, never read);
`AudioEffects::operator!=`; `VlcSource::ChapterMark` (the same as `Chapter`); `refresh_bar()` (only
calls `apply_speed()`); the empty vmem unlock and cleanup callbacks (vmem takes null); the libVLC
argument of `NetworkPage` (always null, `set_vlc` follows); the icons back, up, trash and usb-white.

Stale comments: "top bar" (`main.cpp`, `pages.hpp`; the shell has a rail now); the rail's tab list
(`nav_rail.hpp`, no Videos); "Two implementations" with three listed, and per-media options "for
experiments" (`playback.hpp`); closed captions and the equalizer "not yet" on the hardware path
(`hw_playback.hpp`, both work); the `--no-lua` comment; the tab list at the top of
`player_screen.hpp`.

Checked, worth keeping:

- Patches 0011 and 0012 come in pairs, both upstream's (42b7fac). The two of each pair touch
  different files. 0016–0018 are taken by upstream's PR #12, so renumbering is not worth it.
- `wnk_bridge` fills fields the app never reads (fourcc, bitrate, SAR, bits per sample, some
  flags). Dropping them changes the bridge's ABI.
- The host stubs at the end of `vlc_source.cpp` only let `hw_playback.cpp` link on the host.

## 19. Picture in picture (research build, 2027-01-01) [dev]

The question: can the picture play in a corner of the screen, with the rest transparent, and with the pointer
outside the picture going to the app below? Only a click on the picture would reach Pylon. The README
still lists picture in picture as "left out on purpose".

What the code already had **[src]**:

- The TV's picture goes where the kit's `PlaybackController::set_video_area` puts it: Starfish
  `SDL_webOSExportedSetCropRegion` (exported window), NDL `NDL_DirectVideoSetArea`. `HwPlayback::apply_area`
  always centred it on the whole 1920x1080 screen. A rectangle smaller than the screen had never been
  tried on a TV.
- The UI clears to transparent over the TV's picture (EGL alpha 8). SDL still marks the whole surface
  opaque unless `SDL_VIDEO_EGL_ALLOW_TRANSPARENCY` is set.
- A lost window focus only releases the keys; the app pauses (Suspended) only when the window is
  minimised or hidden.
- Neither the kit nor its SDL sets a window type, `needFocus` or an input region. Under a card the rest of
  the screen is black and the app below stops (webocu-dock `docs/verified.md`).

What webocu-shades measured on the webOS Hub (.98) with the same SDL-webOS tag **[HW, webocu-shades]**:

- An overlay window (`_WEBOS_WINDOW_TYPE_OVERLAY`) with `needFocus=false` and a small input region works:
  keys and the pointer outside the region go to the app below. The compositor still gives a new window
  the remote at start; setting `needFocus` true, then false hands it back.
- The app manager closes an overlay about 2 minutes after the last key that reached it (reason
  `userTimeout`); `keepAliveApps` does not help. Starting a full-screen app hides or closes it
  (`windowPolicy`).

The research build:

- Pylon's own SDL-webOS: `third_party/SDL-webOS`, webosbrew's tag `release-2.30.12-webos.6` plus commits
  on branch `pylon` (389165073; 4a087af16 and 3522dec64, the new surface below): the hints `SDL_WEBOS_WINDOW_TYPE`, `SDL_WEBOS_SURFACE_PROPS` (`name=value;…`)
  and `SDL_WEBOS_INPUT_REGION` (`x,y,w,h`, `none`, or empty for the whole surface), taken from
  webocu-shades, and a `Wayland_ShowWindow` that makes the shell surface again after a hide. The kit is
  untouched: `app/CMakePresets.json` points its `WNK_SDL_WEBOS_REPO`/`WNK_SDL_WEBOS_TAG` at the clone, and
  the kit's two patches go on top of it. Nothing is pushed.
- Launch parameters: `{"play": path, "pip": true, "windowType": "overlay"|"popup"|…}` (the TV runs of
  2027-01-01 below took the box as `"pip": "x,y,w,h"`). Before the window exists, `main()` sets the window
  type (floating by default, after the runs below; overlay was the first), `needFocus=false`, no input region
  and `SDL_VIDEO_EGL_ALLOW_TRANSPARENCY`; the player puts its box in the input region when it opens. The
  launch call needs the top-level `"noSplash": true` (below). A relaunch cannot change a running window's type.
- From the player: the control bar's button (after Picture), the panel's Playback tab ("Picture in picture")
  and, when the Player tab says so (Back button → Press: Exit or Picture in picture; `back_pip`, off by
  default), the Back that would close the player. That Back asks nothing: "Press twice to close" still asks
  before Exit. A video only; not in the box already. `App::enter_pip` sets the floating type and
  transparency hints, then hides and shows the window (the fork's `Wayland_ShowWindow` makes the shell
  surface again with the new type); the pause that hiding brings (Suspended) is skipped for that switch.
  On the webOS side the fork gives a window a new `wl_surface` when its type changed while hidden (P8
  below), and the player opens the TV's picture again on it.
  Host shots: the window's pixels outside the box go to alpha 0 on both ways in.
- The box: a corner and a size (XS 384x216, S 512x288, M 640x360 by default, L 768x432, XL 960x540), 48 px
  from the screen's edges (`pip::box`), picked in the player panel's Video tab ("Picture in picture":
  Corner, Size) and kept in the settings (`pip_corner`, `pip_size`). A change made on the whole screen
  applies at the return to the box.
- In the box the player draws only the picture: no controls, clock or spinner; subtitles on the picture.
  On the TV's decoder the picture only fits the box (no Fill, zoom or crop: the TV cuts the picture
  at the screen's edges, not the box's). A key that reaches the window, or a focus gained, hands the
  remote back. No toast in the box ("Continuing from …" would show over the app below). The pointer
  moving in the box shows, for 3 s, a whole-screen button in its middle and a close button in its corner,
  each with its own dark round backing in the SVG (the theme's button backing, white at the glass theme's
  low alpha, did not show over a picture on the TV); a click elsewhere on the picture does nothing more.
  Only the close button leaves picture in picture. Whole screen: the whole input region,
  `needFocus=true`, the controls. Close: the window left empty (no black screen over the app below). Back
  on the whole screen, after the panel and the controls, returns to the box; Stop closes. Leaving the
  player quits the app.
- Host shots (`build/pip-shot`): the picture in the box, alpha 0 everywhere else; a key in the box shows no
  controls; the two buttons after a move; the whole screen and the app quitting after a click on each;
  the panel's new rows; a size picked there taking effect at the return to the box and kept for the next
  start.

Where the 120 s come from **[HW .98, read-only]**: `StarfishScreenSaverView.qml` in the surface manager's
QML (`/usr/lib/qml/WebOSCompositor`) has a `userActivityTimer` of `com.webos.surfacemanager.userActivityTimeout`
(120000 by default), one for the whole TV. A key, the cursor shown or hidden, a touch or a notification restarts
it; it expires only while the cursor is hidden. Then `views.starfishOverlay.close({reason: 'userTimeout'})`
closes every overlay (but the store demo). The luna method `com.webos.surfacemanager.screenSaver/restartUserActivityTimer`
restarts it and is in the `public` group of `compat.api.json`. The floating view (`_WEBOS_WINDOW_TYPE_FLOATING`,
`StarfishFloatingView.qml`, AirPlay's small window) is not closed by it: only by the window policy or another
floating window. It is a window of its surface's size, placed by the window property `windowPosition`, and it
takes `needFocus=false`. An overlay is placed with `windowPosX`/`windowPosY` and is its surface's size too. The
overlay property `playVideo=true` sends the card below to the background: not for picture in picture.

The open-source surface manager (webosose/luna-surfacemanager, `WebOSSurfaceItem::contains`) hit-tests the
pointer with the surface's input region, so a click outside it goes to the item below. On the Hub
something above the card still takes it (P2); what, is not read yet: the candidates are the overlay's
container (`containerController.js`) and `controllers/StarfishAccessControlPolicy.qml`.

On the TV (.98, 2027-01-01; Lampa in front; 0.2.3 research build):

| | Probe | Result |
|---|---|---|
| P0 | Where the 120 s of `userTimeout` come from (read-only: the surface manager's and SAM's files) | Found, above |
| P1 | `{"play": …, "pip": "1232,672,640,360"}` over Home: the picture in the corner, the rest transparent? A file each for Starfish (H.264/HEVC), NDL (VP9, MPEG-2) and the software path | Starfish, H.264 720p: yes, the plane at 1232,672 640x360, Lampa around it. The first launch (ares-launch) got SDL_QUIT after 8.4 s, the surface manager logging `visible:false`, cause unknown; the second one (luna-send) stayed. NDL and the software path not run |
| P2 | The pointer outside the box reaches the app below, inside reaches Pylon; arrows and OK go to the app below | First no; it was Lampa: restarted, it takes the clicks around the box (floating, below) |
| P3 | Ten minutes: does `userTimeout` close an overlay that plays? | Alive after 3.7 min, but the viewer was pressing keys: not settled |
| P4 | Over an app that plays its own video (YouTube, Lampa): which one loses the decoder? | |
| P5 | Another app started from Home while the box shows: is Pylon hidden or closed, does it come back? | |
| P6 | P1–P5 with `"windowType": "popup"` | |
| P7 | A click on the box: the whole screen, keys reach Pylon, Back returns to the box | Yes (no way to close yet then: the close button came after) |
| P8 | From a normal card session: the window type changed with a hide and show (the patched `Wayland_ShowWindow`), or a relaunch with `{"play", "at", "pip"}` | Yes, on a new surface: the box over Lampa with Lampa in front, the pointer in the box (hover, whole screen, close) |

Floating (.98, 2027-01-01, 0.2.3 build 6c444eae, over Lampa): launched as usual, the app manager's splash
(`splash` event, `showSplash: true`) covered the whole screen and stayed. The surface manager closes it when the
app's surface opens in the card view (`StarfishViewStateController.qml`, `onSurfaceOpened`), or on its `pause`
or `stop`; a floating surface does neither (the splash has only its own timeout). Launched with the top-level
`"noSplash": true` (`applicationManager/launch {"id", "noSplash": true, "params"}`): no splash, Lampa stays in
front (`getForegroundAppInfo`), the picture in the corner over it (`build/pip-probe/tv-pip-4.jpg`). Pylon did
not get the window focus.

P2 with floating: the pointer outside the box still does not reach Lampa (the buttons in the box show on
hover). Not the TV's picture either: the same with `"decoder": "software"` (no exported window). Ruled out
by reading the Hub's surface manager: LG's `WebOSSurfaceItem::contains` exists (as in OSE, the input region);
the floating view consumes no mouse events (`consumeMouseEvents` is false by default; true only for the card,
HCAP, overlay group and screen saver views and the base `OverlayView`), its surface container has no mouse
area (the toolbar is AirPlay's only), `containerController.js` only scales, the access policy only opens and
closes views; `cloudgame_active` (SDL-webOS sets it by default) is read nowhere in the QML or the compositor
libraries. Then webocu-shades over the same Lampa did not pass the clicks either: Lampa itself was stuck. After
Lampa was restarted, both Shades and Pylon's floating box passed them: the clicks around the box reach Lampa,
the ones in it reach Pylon, and the TV's screen capture shows what the screen does (`tv-pip-7.jpg`).

P8 (.98, 2027-01-01, 0.2.3 bf2c9280, Pylon started as a card over Lampa): the hide and show gives a floating
window at once (`NL_VSC` visible, `_WEBOS_WINDOW_TYPE_FLOATING`), but the card view still holds the same
surface item (the `wl_surface` outlives the shell surfaces; an unmap only resets `compositor.fullscreen`).
With no card left, the app manager starts the last app (`NL_APP_LAUNCH_BEGIN` bylampa.tv, caller
`last_input_handler`, mode `last_input`). When that app shows, `StarfishFullscreenView.__removeCurrentFullscreenItem`
takes Pylon's item out of the floating view: parent `hidden`, `Qt.WindowMinimized`. Pylon gets `minimized`
1.2 s after the switch. The first build then paused in the background and showed nothing. The next one made the
window once more on that minimise, with no pause: the floating view kept it, and the picture played on in the
corner over Lampa, with Lampa in front. The box was black for about a second during the switch (`tv-pip-14.jpg`,
`tv-pip-15.jpg`). Back, once the Player tab says Picture in picture, did the same (`tv-pip-21.jpg`), and the next
Back went to Lampa. The Playback tab's row did the same too (`tv-pip-25.jpg`). But the viewer saw no buttons on
hover, and clicks in the box went to Lampa: Pylon got no pointer event at all. Why, from OSE's
`webossurfaceitem.cpp`: `WebOSSurfaceItem::setState` calls `setEnabled(Qt::WindowMinimized != state)`, with the
comment "If state is minimized, ignore all input events". Only the compositor's QML sets an item's state. The card
view minimises every item it lets go of (`__removeCurrentFullscreenItem`, also on a live `_WEBOS_WINDOW_TYPE`
change), and the floating view never sets it back. So a surface that was once a card keeps its picture as
floating, but never takes input again. `requestStateChange` from the client cannot help: it only asks for minimise
or full screen. Fix (fork commit 4a087af16): `Wayland_ShowWindow` gives the window a new `wl_surface` when
`SDL_WEBOS_WINDOW_TYPE` differs from the one its shell surface got. This means new EGL and Wayland objects on the
same GL context, as `Wayland_CreateWindow` makes them. A new surface is a new item, as when the window starts
floating. The old surface stays unmapped until the window goes: the card view minimises that one, and the video
window exported on it stays a valid object. The player then opens the TV's picture again, on the new surface
(`reopen_plane`, no toast). The remake after the minimise is gone.

The new surface on the TV (0.2.3 bcdfbeae): floating and visible at once, no minimise later, the picture again in
the box (`_Window_Id_74`). But the rest of the screen was black and Pylon stayed the foreground app: the card view
kept the old, unmapped item, so the app manager started no last app. Fork commit 3522dec64: before it drops the
shell surfaces, `Wayland_HideWindow` gives the old one the new `_WEBOS_WINDOW_TYPE` too. Then (1627499e) the card
view lets go of it, the app manager starts the last app (bylampa.tv, `last_input`) 1 s after the switch, Lampa is
in front, and the box plays over it. Pylon stays Running (no minimise, frames at 60 per second). The `NL_VSC`
line `visible: false`, `_WEBOS_WINDOW_TYPE_FLOATING` 0.2 s after Lampa's launch is the old item: a build that drew
the box's buttons all the time showed them over Lampa after that line (`tv-pip-52.jpg`, `tv-pip-53.jpg`).

The pointer cannot be tested without the remote. The Magic Remote's device (`/dev/input/event3`, "LGE M-RCU -
Builtin [0]") takes `ABS_X`/`ABS_Y` in screen pixels (0–1920, 0–1080) and `BTN_LEFT`, and writes to it reach the
compositor: a click closed Lampa's screen saver. But moves written there bring no cursor, and no app gets them:
Pylon logged no pointer event in a floating window started fresh either, where the remote's buttons do show on
hover. A written click lands where the cursor was, not where the writes put it.

With the remote (0.2.3 96af5af4, Pylon started as a card over Lampa, the bar's button): the buttons show on hover,
the whole-screen button and close work, and the pointer outside the box leaves Pylon (`left`). The box stayed 28
minutes with no key for Pylon and was not closed. But sound: Lampa played audio while Pylon was in the box, and
Pylon's pipeline got Starfish event 10002 `{"serviceType":"audio", "audioSinkType":"main_sound", "code":16}` (the
kit only logs it: `ResourceLost` comes from NDL only, and the controller pauses on it). Back on the whole screen,
the floating window got no sound back: the TV gives the main sound to the app in front, and that was still Lampa.
So the whole screen is a card again (`App::pip_window`: each way a new surface and the picture opened again).

Who has the sound, for the app: `com.webos.media/getActivePipelines` lists each app's pipeline with its resources
(`MAIN_SOUND` on the one heard), but it is in the `media` and `private` groups, and a developer-mode app gets
`public` only (`/var/luna-service2-dev/client-permissions.d/com.sostk.vplayer.app.json`). The public
`com.webos.media/getForegroundAppInfo` lists the apps with media and their `playState`, not who is heard (Lampa
said "playing" while Pylon had `MAIN_SOUND`). The public `com.webos.media/subscribe` on Pylon's own `mediaId` sends
nothing while it plays; whether it reports the sound going is not known yet. Root can ask: through Homebrew
Channel's `exec` (`root_exec`), `getActivePipelines` answers in 150–250 ms. So on each new hover the box asked once and
showed a mute sign in its other top corner while another app had `MAIN_SOUND` (removed since: see below). A service in the package would not help: a Developer Mode
service gets the same `public` group. Over Lampa with its player open, Lampa takes the sound about 3 s after it is
in front again (event 10002 `audio` at 20109 ms, 3 s after the switch), so the box is often silent there.

With the remote (0.2.3 5387f020, over Lampa): the whole screen, a card again, gets the sound (`MAIN_SOUND` moves
to Pylon), and back in the box Lampa takes it again 1.5–8 s later. The mute sign hardly ever showed: twice Homebrew
Channel's `exec` gave no answer within 3 s, and the other hovers came while Pylon had the sound. The watch on
`com.webos.media/subscribe` for Pylon's `mediaId` got its first reply only, never one for the sound going. But the
event 10002 that Pylon's pipeline gets says both what was taken and when: `"code":16` with `"serviceType":"audio"`
when Lampa played audio (the sound only), `"all"` with `"videoSinkType":"main_video"` when it played video (the
picture too). Pylon's own switches give it too: `16`/`all` to the old pipeline when the whole screen opens the
picture again, `8` when the box does. So in the box a `16` means another app: the box pauses
(`pip::media_change` now, a log sink in `main.cpp`: the kit only logs the event), and the whole screen plays on.
With the pause the mute sign said little more, and it needed root: it is gone, with its root query. The
software decoder gets no such event. A file another app sends while the box shows (a relaunch with `play`) opened
in the box too; it opens on the whole screen now, a card again.

Launching another app (Reelo, `requiredMemory` 192, over Lampa with the box up; 2027-01-02) closes the box: SAM's
life events give `close`/`stop` for `com.sostk.vplayer` and `webocu.shades` with `"reason":"memoryReclaim"` in the
same second as Reelo's splash, while Lampa only goes to the background. The splash is not the cause. The Hub's
memory manager is `memchute` (`/etc/palm/memorymanager-conf.json`, `luna://com.webos.memorymanager`, every method
private or system). With the box over Lampa its `getUnitList` puts Lampa, Pylon (71 MB) and Shades in the
foreground group (12); 354 MB usable, and the `medium` level starts below 232 MB, so a 192 MB launch has to free
memory. SAM keeps the card last in front (`LastAppExceptionWindowType` in `/etc/palm/sam-conf.json`: card,
restricted, home), and the floating and overlay windows go. AirPlay's own floating window is in memchute's
`InputListLite` (group 7, above apps' 3); `KeepAlive` is group 13. An app cannot raise its group itself: appinfo has
no such field. With nothing in front (the app below closed), the compositor hides the floating window
(`NL_VSC visible:false`) and Pylon gets `SDL_QUIT`.

Tried once with root (until the next reboot): a copy of `memorymanager-conf.json` with `com.sostk.vplayer` in
`InputListLite`, bind-mounted over the original, `systemctl restart memchute` (`memchute-ready` and
`preload-manager` came back too). `getPolicy` then lists Pylon in `inputApp` (Lampa was already there), and
`getUnitList` flags it as an input app (the `IN` column). With the box over Lampa, Reelo's launch closed nothing
(twice, once with Pylon playing at memchute's `medium` level, 260 MB usable). A 200 MB app launched over Reelo with
the box up made memchute close Reelo, not Pylon. Reelo took the picture and the sound as it started (it resumed
its own video): `10002` `all`, `16`, and the box paused. The paused box was then see-through (the other app's
video showed in it); now the empty software view fills it black until the whole screen takes the picture back.

That change is now Settings → Root → Survival mode: the toggle runs `scripts/survival-mode.sh on ID…` or `off` as
root, and the script does the rest. The IDs are Pylon's, and Media Player's too while Pylon opens instead of it
(Settings → Root, default-player.sh). `on` makes the copy from the TV's own file (the IDs first in `InputList`
and `InputListLite`, however the file is spaced, without the last comma in an empty list), fails without the
file or the lists, bind-mounts it, notes the IDs in `/tmp/pylon-memorymanager-ids` and restarts memchute (the
mount comes off again if the restart fails). `off` takes the mount away and restarts memchute. Each does nothing
when the TV is that way already; `on` with other IDs makes the copy again. So Pylon runs `on` at every start
while the setting is on (the mount goes with a reboot, and the IDs follow a change of the Media Player setting,
which closes Pylon), and Reset runs `off`. The Hub's sed is busybox (with `-E`), and its file is spaced
`"InputList":[`, with no empty lists or comments.
The box buttons are bigger (56 px corners, whole screen top-left, × top-right) with a play button
(80 px) in the centre while paused: it plays on in the box, or reopens the picture if another app took it. Back no
longer enters the box (the player panel's Back row is only the double press): the box opens from the bar button only
(the Playback tab's row is gone too), and on the whole screen Back closes the player.

Play in the box after another app took the media (2027-01-02, .98, Reelo over Lampa; the play button clicked
through a test build's relaunch parameter, since written pointer events reach no app). While Reelo plays in front,
the TV gives a box nothing: a new pipeline from the box (0.2.3 reopened one when the picture had gone) gets
Starfish `event type=18 num=601 Scaler Resource Allocation Failed`, the NDL rescue fails the same way, and the
player took it for a bad file and went down the folder until it closed. `getActivePipelines` (as root) kept
`MAIN_SCALER` and `MAIN_SOUND` on Reelo's `avconnector` all along. Tearing Pylon's own pipeline down also sends it
`10002` code 16, which read as another app again. When Reelo closes, the TV gives both back to Pylon's paused
pipeline by itself, with `event type=10001 num=0 {"serviceType":"all",...}` (no code). So the box now tracks
both lines (`pip::media_change`): taken, it pauses (black if the picture went); back, its frame shows again; play
only unpauses, and while they are taken it says "Another app is playing. Stop it, or open the whole screen." (the
user's choice over going to the whole screen or resuming by itself). Both cases checked on .98: the notice over
Reelo (box paused, nothing reopened); after Reelo closed, play went on with `MAIN_SCALER`/`MAIN_SOUND` on Pylon.

Test keys without the remote: python3 on the TV writes `input_event`s to the IR remote's device
(`/dev/input/event1`, "LGE RCU"). Arrows and OK are the usual evdev codes; Back is 412 (`KEY_PREVIOUS`; SDL-webOS's
`IR_KEY_BACK` 420 is the xkb code, evdev + 8), not `KEY_BACK`.
