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
