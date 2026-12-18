# TV test plan

What has been built and tested on the desktop host but **not yet on the TV** (OLED65C1PTB,
webOS 6.5.3), followed by a short regression pass over what the TV already verified. Each item says
how to test it, what should happen, and what the log shows.

## Setup

- Test media: `app/tools/test-media/make.sh OUT_DIR` on the desktop, then copy `OUT_DIR` to the USB
  drive as `wnk-test/subs/` (`ares-push -d tv OUT_DIR/. /tmp/usb/sda/sda1/wnk-test/subs/`).
- Install: `cd app && ./build.sh webos && ARES_DEVICE=tv ./build.sh install`.
- Log: `/tmp/com.sostk.vplayer/events.log` on the TV
  (`ares-shell -d tv --no-pty -r 'tail -f /tmp/com.sostk.vplayer/events.log'`).
- Remote keys without the remote: `app/tools/tv-keys.sh up down ok back red …`.
- Launch with parameters: `ares-launch -d tv com.sostk.vplayer -p '{"play":"<path>"}'`
  (also `"at"` seconds, `"panel"` (`audio` … `info`, `player`), `"decoder"`, `"vlcOptions"`, `"browse"`).
  A player started with `"play"` quits Pylon when it is left (Back, Stop, end of the file), as when
  another app (Lampa) starts it; add `"onClose":"back"` to return to Pylon's screens instead.
  Such a launch never shows Pylon's home: after the TV's splash (black, the logo in the middle) a
  plain black screen stays until the player, and again after Back until the app has quit. Back on that
  black screen returns to the app that started Pylon. (The splash is `appinfo.json` "splashBackground"; uninstall
  first if the TV still shows an older one.)
- Needed on the network for section 3: a DLNA server (a NAS, Plex, Jellyfin or minidlna), an SMB share
  with a password (a NAS or Windows), optionally NFS/FTP/SFTP servers (for 3.16–3.17 an FTP server
  with MLSD and one without, such as vsftpd). Dates on SMB, NFS, SFTP and FTP need libVLC built with
  patches 0011/0012 (`make libvlc-rebuild`).
- The test media include `teletext.ts` (page 888, German), `captions.mkv` (CEA-608) and `Music/`
  (`Test Artist/Tagged Album`, `Other Artist/Untagged`); about 420 MB, made in under a minute.

## First pass (about an hour)

The riskiest items first: what has never run on the TV and could crash, hang or misbehave there.
Then the rest of the sections as time allows.

1. **Start:** 1.1, 1.2, 1.4 (a crash or hang here blocks everything else)
2. **Regression:** 9.1, 9.2, 9.3, 9.7 (Dolby Vision, seeking and subtitles still as before)
3. **Audio effects:** 7b.15, 7b.16, 7b.17 (the file reopens; VLC filters before the TV)
4. **Picture:** 7b.3 (fill and zoom: a picture area larger than the screen)
5. **New subtitles:** 7b.14 with `teletext.ts`, 7b.18 and 7b.19 with `captions.mkv`, 7b.1, 7b.10
6. **Library:** 7b.13 (thumbnails: speed, memory, the player unaffected), 5.1, 5.6, 5.7, 6.1, 6.2
7. **Network:** 3.1, 3.3, 3.4, 3.6 (SMB with a password)
8. **Writing to the drive:** 7b.11 (snapshot), 7b.12 (a playlist)
9. **Shutdown:** close the app while thumbnails are being made, and while an album's tags are read;
   it closes within a second or two (log: `shutdown` lines)

## Results of the first pass (2026-11-25, OLED65C1, webOS 6.5.3)

| Item | Result |
|---|---|
| 1.1–1.4 install, DB8, HTTP, libVLC | Pass (libVLC ready in ~250 ms) |
| 9.1, 9.2, 9.3 Dolby Vision P7→8.1 and 8.1, skips | Pass (0 dropped; the TV shows its Dolby Vision badge; skips land in ~0.2 s) |
| 9.7, 7b.1 subtitles | Pass after fixes: SubRip lines through libass were tiny with a stray comma (wrong Format line), only the first showed (ReadOrder), `<i>` was lost, lines sat under the control bar |
| 7b.3 aspect and zoom | Pass (4:3 → 240,0 1440×1080; zoom 125 % → a rectangle larger than the screen, accepted) |
| 7b.14 teletext | Pass after a fix: every .ts fell back to software after 15 s (stream ids by PID) |
| 7b.18 captions | Pass after a fix: captions chosen after the start missed what was already read |
| 5.1, 5.6, 5.7 music | Pass |
| 6.1, 6.2 resume | Pass |
| 7b.11 snapshot | Pass (1920×1080 PNG in "VPlayer snapshots") |
| 7b.13 thumbnails | Pass (~0.33 s each on the TV) |
| Shutdown during thumbnails and tag reading | Pass (0.6 s and 0.2 s) |
| 3.1 discovery | Runs, 0 servers here; `socket bind error` from SAP at start (harmless) |
| 7b.15–7b.17 audio effects | Mechanics pass (gain in the transcode chain, reopen in ~0.2 s); **by ear: not yet** |
| 8.1, 8.2 software path (full range, the phone recording, 1080p H.264) | Pass after a fix: VLC 3's vmem made VLC scale every picture (patch 0005); now 0 pictures lost (was ~60 %) |
| 3.9 HLS over HTTPS | Pass after fixes: GnuTLS trusted no certificate (now the TV's /etc/ssl/certs), and the TV decoder path refused HLS's stream numbering; plays 320×184 → 1080p60, 0 dropped |
| 4.2–4.4 playlists and IPTV | Pass after a fix: a list opened right after entering the tab was cancelled by the drive scan; iptv-org's 12 125-channel index shows in 0.4 s with logos; a channel plays on the TV decoder |
| 7b.19 captions across a seek | Pass (no stale line after the seek) |
| Audio and subtitle languages (new) | Pass (French audio track chosen; subtitles always on) |
| Effects debounce, Continue watching thumbnails | Pass |
| 3.6 SMB playback (test share: `app/tools/smb-test/run.sh`) | Pass: TV decoder, skips land in ~50 ms, 0 dropped |
| 3.7 subtitle file beside a video on the share | Pass after a fix: VLC 3 never used it for network files; the app now adds what VLC's listing matched |
| 3.3, 3.5 sign-in needed, wrong password | Pass after fixes: the dialog now comes on the TV decoder path (it fell back to software); Back ends it once; no password in VLC's messages |
| 3.4 signing in with the remote, "Remember" | Not yet: text goes in only through the TV's keyboard (needs a person) |
| 7b.12 playlist | Not yet (typing a name) |
| 3.14 live HLS with no track in its parse (3ABN Kids) | Pass: the probe found 2 tracks in 5.1 s; plays on the TV decoder, 0 dropped (the start takes ~12 s: worth shortening) |
| 7b.20 CEA-708 captions | Pass ("DIGITAL CAPTIONS (CEA-708)" at 1 s, "café (708) at 6 s") |
| 7b.21 custom equalizer | Pass (the bands dialog; one reopen per pause, afilter="equalizer", VLC took the bands) |
| 7b.22 subtitle file from a share | Pass after a fix (VLC's listing attached the file to its video instead of listing it) |
| 7b.25 a long Choice list | Pass (the kit's fix: the list scrolls with the focus) |
| Regression: DV Profile 7 TrueHD, skips | Pass; skips now use the kit's splice (the decoder's clock runs on; the shown time is right) |
| 3.1, 3.2 DLNA (test server: `app/tools/net-test/run.sh`) | Pass: "VPlayer test · DLNA media server" found; its folders browse (All Video: 15 files); a video plays on the TV decoder in 0.7 s |
| 3.8 FTP | Pass: plays on the TV decoder; a skip lands where asked |
| 7b.6 DVD menus (test DVD) | Pass after three fixes: square pixels on the software path (aspect from VLC's output, patch 0008); the menu chosen from Titles early in a title ended the playback (libdvdnav, patch 0009); with menus off the disc still went to its menu (the main film now starts). The menu's highlight moves with the arrows, OK plays, titles return to the menu; film 25 fps, 0 lost. Blu-ray: no test image yet |
| 7b.23 crop, zoom (`letterbox-4x3.mp4`) | Pass after a kit fix: on the TV decoder only the first placement took effect (aspect, zoom and fill changes did nothing); the kit now uses the exported window's crop region. Crop 16:9 fills the screen on both paths; videooutput confirms the source rectangle |
| 7b.24 frame by frame | Pass (software path: 3 OKs, frames 543 → 546) |
| 7b.26 DVD folder (VIDEO_TS) | Pass: disc tile first in the folder; menu in 60 ms |
| 7b.27 compressor, spatializer, pitch | Pass (loaded by VLC on both paths; the pitch shifter's empty first block made Starfish fail: fixed). Normalise and wider stereo did nothing on the software path before (filters never reached VLC's audio output): fixed. By ear: not yet |
| 7b.28 rotate, mirror | Pass (software path) |
| 7b.29 visualisation | Pass (Spectrum on a tone, live) |
| 3.8 SFTP (stock OpenSSH 10) | Pass after two fixes: opening one ended the app (libgcrypt found no /dev/random in the app's jail: patch 0006), then every current server refused VLC's old key exchanges (libssh2 now on OpenSSL: patch 0007). First frame 2.4 s, skips land |

Follow-ups found in the first pass (effect changes reopening once per step, no thumbnails on
Continue watching) are done.

## 1. Install and start (new permissions)

| # | Test | Expected | Log |
|---|---|---|---|
| 1.1 | Install the new package | Installs; `database.operation` is asked for in appinfo.json | — |
| 1.2 | Start the app | Home appears; the key/value store is DB8 | `storage.kv supported db8`, `[history] 0 entries` |
| 1.3 | HTTP transport | libcurl found | `net.http supported` (and an http cache line) |
| 1.4 | libVLC with SMB2 and one merged FFmpeg plugin | starts as before (~430 → fewer modules); MKV/MP4/AVI still open | `libVLC 3.0.24 … ready` |
| 1.5 | webOS 7–11 TVs (a C2, a G4), if available | The app starts and plays; kit's verify.sh says the package loads on 5.3–11.2 | — |

## 2. Settings

| # | Test | Expected |
|---|---|---|
| 2.1 | Top bar → settings icon | "Settings": Decoder, Continue where I stopped, About VPlayer, Close |
| 2.2 | Decoder → Software (VLC) only, play `two-audio.mkv` | Format chip says "software"; restart the app: still software |
| 2.3 | Decoder back to Automatic | The next file plays on the TV decoder again |
| 2.4 | About VPlayer | libVLC version and start time |

## 3. Network (never run on the TV)

| # | Test | Expected | Log |
|---|---|---|---|
| 3.1 | Network tab, wait 5 s | DLNA servers appear (and SMB/NFS NAS boxes that announce themselves over mDNS) | `[network] discovery: upnp`, `discovery: microdns` |
| 3.2 | Open a DLNA server | Its folders; a video plays on the TV decoder | `[network] list upnp://…` |
| 3.3 | Add a server → SMB, the NAS's address, a share | A sign-in dialog appears (user name, password, "Remember on this TV") | `[dialogs] sign-in sent` |
| 3.4 | Sign in, remember on | The share's folders; leave and open again: no second prompt (libVLC keystore) | — |
| 3.5 | Wrong password | The dialog comes back or an error notice; no hang | — |
| 3.6 | Play an MKV from the share, skip ±10 s | Plays on the TV decoder; skips land as on USB | `seek landed` |
| 3.7 | A video with a `.srt` beside it on the share | Subtitles found and shown (VLC's autodetect over SMB) | `subtitle stream` |
| 3.8 | NFS, FTP, SFTP servers (if available) | Same as 3.3–3.6 | — |
| 3.9 | Open a network stream → `https://test-streams.mux.dev/x36xhzz/x36xhzz.m3u8` | HLS plays; it appears under recent addresses | — |
| 3.10 | An https stream with a self-signed certificate | A certificate question with VLC's choices | — |
| 3.11 | Red on a saved server / recent address | "Forgot …"; gone after a restart | — |
| 3.12 | Unplug the network while browsing | An error message in the folder, no freeze | — |
| 3.13 | Home → "Open a stream" card | The Network tab's address dialog | — |
| 3.14 | An SMB folder of videos → the sort button (or Yellow): Newest, then Oldest | Folders first, then files by modified time; each tile and list row shows the date the NAS shows (`ls -l`, Explorer's "Date modified"), in the TV's local time | `[network] list smb://…: N entries, M dated` (M > 0), `[ui] network view … sort newest` |
| 3.15 | An SMB folder holding only folders (one per film, seasons) | Sorting by date is offered; the folders newest first | `M dated` (M > 0) |
| 3.16 | The same on NFS, SFTP and an FTP server that lists with MLSD (ProFTPD, Pure-FTPd, FileZilla Server) | Dates and order as in 3.14 | `M dated` (M > 0) |
| 3.17 | An FTP server without MLSD (vsftpd) | Listed by name; no date on the tiles, sorting by date not offered | `0 dated` |
| 3.18 | A DLNA folder → Newest | As before: by the server's dates (dc:date) | `M dated` |
| 3.19 | An SMB server's list of shares | By name, no dates, sorting by date not offered | `0 dated` |

## 4. Playlists and IPTV (never run on the TV)

| # | Test | Expected |
|---|---|---|
| 4.1 | Playlists tab | `local.m3u` and `local.pls` from the drive listed |
| 4.2 | Open `local.m3u` | Its two entries; one plays, Next goes to the other |
| 4.3 | Add a playlist → an IPTV provider's M3U address | Groups (group-title), then channels with logos; a channel plays |
| 4.4 | A large IPTV list (10 000+ channels) | Opens within a few seconds; scrolling stays smooth |
| 4.5 | An HLS master playlist added as a list | Plays as a stream instead of listing |
| 4.6 | A live TS channel | Plays; no resume point is kept (live) |
| 4.7 | Red on an added list, restart | Forgotten |

## 5. Music (never run on the TV)

| # | Test | Expected |
|---|---|---|
| 5.1 | The test media's `Music/` (or your own `Artist/Album/*.mp3` with `cover.jpg`) | Music tab: albums with covers, "Shuffle all" first |
| 5.2 | Open an album, play a track | Plays (software path, PulseAudio); the player shows the cover; the next track follows |
| 5.3 | Shuffle all | Tracks from every album in random order |
| 5.4 | FLAC, AAC/M4A, OGG, Opus, WAV tracks | All play |
| 5.5 | Unplug the drive | The albums go; plug it back: they return |
| 5.6 | Open an album of tagged MP3/FLAC files | Within a second or two: "1. Title", the artist and the length on each track, in track order; plays in that order |
| 5.7 | Music → Artists (a drive laid out Artist/Album/tracks) | The artists with album counts; one opens "Play all" and their albums; Back retraces each step |

## 6. Resume and history (never run on the TV)

| # | Test | Expected | Log |
|---|---|---|---|
| 6.1 | Play `two-audio.mkv` for 1 minute, Back | Home opens on "Continue watching" with it ("From 1:00", minutes left) | `[history]` writes, no "not stored" |
| 6.2 | Open it again | Starts at about 1:00 with "Continuing from 1:00…" | `starting at` |
| 6.3 | Playback tab → Start from the beginning | Back to 0:00 | — |
| 6.4 | Play to the end | It leaves "Continue watching" | — |
| 6.5 | Restart the app, then reboot the TV | The list and resume points are still there (DB8) | `[history] N entries` |
| 6.6 | Settings → Continue where I stopped off | Files start at 0:00 | — |
| 6.7 | A network file and an IPTV channel | The network file resumes; the live channel is not kept | — |

## 7. Subtitles added since the last TV run

| # | Test | Expected | Log |
|---|---|---|---|
| 7.1 | `ass-font.mkv` | The centre line is in DejaVu Serif (the embedded font), the others in Inter | `1 fonts attached`, `1 attached font(s)` |
| 7.2 | `dvb.ts` (TV decoder) | "PGS N.0 s" labels shown as DVB bitmaps at the bottom centre, white with a black outline | `subtitle stream 2: dvbs` |
| 7.3 | `dvb.ts` with Settings → Software | VLC's own DVB rendering, for comparison | — |
| 7.4 | A real DVB recording (from a TV or set-top box) | Subtitles show and clear on time | — |
| 7.5 | A real MKV with ASS and fonts (anime release) | Styled as authored | — |

## 7b. Player additions (never run on the TV)

| # | Test | Expected |
|---|---|---|
| 7b.1 | `subs-srt-ass.mkv`, English SRT track, at 0:06–0:12 | The `{\an8}` line is at the top (libass); other lines at the bottom |
| 7b.2 | Player panel → Player → SUBTITLES: Size Huge, BACKGROUND Transparency 30 %, Colour Navy; SRT on both decoders, while it plays | Bigger text on a navy box. TV decoder: at once, no pause. Software (`"decoder":"software"`): from the next line |
| 7b.3 | Video tab → aspect 4:3, 16:9, Stretch, Fill; zoom 150 % on the TV decoder | The picture's area changes; Fill and zoom past the edges (check Starfish accepts it) |
| 7b.4 | Playback → Jump to time "0:30", "95", "1:75" | Jumps; the last says it is not a time |
| 7b.5 | Playback → Add a bookmark here, twice at different places; restart the app | Both bookmarks listed and jump there |
| 7b.6 | A DVD ISO (`tools/test-media/make_dvd.sh`) and a Blu-ray ISO | Starts at the disc's menu (software path): arrows and OK choose, Back shows the controls; Playback → Titles has "DVD Menu" and the titles; with Settings → Disc menus off, the main film starts at once |
| 7b.7 | Top bar → search, type part of a file name with the remote's keyboard | Results as you type; one plays |
| 7b.8 | Audio delay +0.5 s on the TV decoder (two-audio.mkv) | Audio comes later after a second or two; no stall | 
| 7b.9 | Settings → Audio to the TV: Always decoded, play thd-20s.mkv | Info: "To the TV … pcm"; plays |
| 7b.10 | Player panel → Player: Colour Yellow, Transparency 50 %; OUTLINE Width Heavy, Colour Red, Transparency 0 %; Position Top, Left, Right, Bottom; Distance from the edge 0 and 300 px; SRT, then `teletext.ts` and `captions.mkv`, on both decoders | Each change shows (software path: colours from the next line, position and distance at once); Left/Right sit in the middle of that side; the bar showing lifts bottom subtitles above it. A styled ASS file and PGS keep their own look. After a restart the look is kept; Settings no longer has the subtitle rows |
| 7b.11 | Software decoder → Video → Take a snapshot | "Snapshot saved…" and a PNG in "VPlayer snapshots" on the drive (can the app write to USB?) |
| 7b.12 | Playback → Add to a playlist → New playlist; Playlists tab | The list with the file; plays; Red removes an entry / the list |
| 7b.13 | Browse a folder of videos, Home "Recently added" | Thumbnails appear one by one (log `[thumbs] … in N ms`); none made while a video plays |
| 7b.14 | `teletext.ts` (then a real DVB recording with teletext subtitles) on the TV decoder | Subtitles list the teletext track; 2–6 s "Teletext page 888…" and "Grüße aus Köln", 8–12 s, 14–20 s with Ä ö Ü ß §; clear between |
| 7b.15 | Audio: Equalizer "Rock", on the TV decoder path | A toast, the file reopens at the same spot (1-2 s), the sound changes; the panel says the TV gets PCM |
| 7b.16 | Audio: Volume boost 200 %, Normalise loudness, Wider stereo (TV decoder, then software path) | Each audible; software path: equalizer and volume change without a reopen |
| 7b.17 | Audio effects back to Off / 100 % on a TrueHD or Atmos file | Passthrough (or the TV's decoding) again after the reopen |
| 7b.18 | `captions.mkv` (then a real US recording with captions) on the TV decoder | Subtitles list "Closed captions (CC1)"; chosen: 1.5–5 s two lines, 6.5 s "café très, España, más", 10.5–14 s one line, 16–26 s roll-up lines scrolling two at a time |
| 7b.18b | An MPEG-2 ATSC .ts (over-the-air) | Plays on the software path (the TV decoder path takes no MPEG-2); VLC's own "Closed captions 1" track |
| 7b.19 | Captions on, then seek | No stale lines after the seek; captions resume within a few seconds |
| 7b.20 | `captions.mkv` (remade by make.sh) → Subtitles → "Closed captions (CEA-708)" | 1 s: "DIGITAL CAPTIONS (CEA-708)" / "second row, from 1 s"; 6 s: "café (708) at 6 s"; gone at 12 s |
| 7b.21 | Audio → Equalizer → Custom → Adjust the bands | Eleven sliders that scroll; on the TV decoder path the file reopens once the sliders rest; log: `afilter="equalizer"` |
| 7b.22 | An SMB video → Subtitles → Load a subtitle file | The share's subtitle files listed ("Looking for subtitle files…" first); one loads |
| 7b.23 | Settings → Subtitle downloads: your OpenSubtitles API key, user name, password; restart the app | Shows "OpenSubtitles · <user>" after the restart (secret store) |
| 7b.24 | A film → Subtitles → Download subtitles → a language → Search → a result | Results (an exact hash match first, for a local file); the chosen one loads; "N downloads left today" |
| 7b.25 | Settings → Audio language (21 options), Down to the end | The list scrolls; every language reachable |
| 7b.26 | Player with the Magic Remote: controls hidden, move the pointer; rest it on the buttons and the seek bar; click the seek bar; Back with the pointer on a button; a launch from Lampa (one file), Left from Back 10 seconds | The controls come back on a move; the ring follows the pointer, the seek bar shows a line under it and a click goes there; after Back no ring stays on the button; Left from the leftmost button does nothing (no ring flying to the top-left corner) |
| 7b.30 | Player panel → Player → CLOCK, on both decoders: Show on, then off; each Corner; Horizontal and Vertical distance 0, 5 and 100 px; Size XS to XL; Format H:MM with AM/PM; Colour Yellow, Transparency 50 %; OUTLINE Heavy, Red, 50 %; restart the app | Off by default. On: the clock stays in its corner with the controls hidden or shown and with the panel open (the bar and the panel may cover it); off: never. At 0–5 px fully on screen (no overscan cut). The time matches the TV's clock; it turns at the minute. The outline is even at 50 %. After the restart the look is kept; Reset to defaults brings back off, top right, 5 px, M, HH:MM |
| 7b.31 | Player panel → Player → CONTROL BAR → Hide after 1 s, then 10 s; close the panel, play; restart the app; Reset to defaults | The bar hides that long after the last key press (1 s, 10 s); the time is kept after the restart; the reset brings back 4 s |
| 3.14 | An IPTV channel whose parse finds no track (iptv-org Kids → 3ABN Kids) | Log `probe: N track(s) from the stream itself`; plays on the TV decoder, not "refused … software path" |
| 3.15 | Network → hold OK on a saved server; with the pointer, a long click on it | Edit / Remove / Cancel; a short OK opens it |
| 3.16 | Sign in to the share with "Remember on this TV", restart the app, open the share | No second sign-in; log `sign-ins saved (Plain): ok` (keymanager3 on webOS 24+) |

## 8. Software path (frame drops, RESEARCH.md §10)

| # | Test | Expected | Log |
|---|---|---|---|
| 8.1 | `full-range.mp4` with Software decoder | Plays; correct contrast (not washed out) | `decoder J420, taken as J420`, then every 5 s `vlc: 5 s: N pictures handed over … lost` |
| 8.2 | The phone recording `lv_0_….mp4` in software | Fewer lost pictures than before (66 of 269) | same lines |
| 8.3 | The MPEG-4 ASP AVI | Note the 5 s lines: are pictures lost (VLC) or gaps long (the app)? | same lines |

## 9. Regression pass (verified on the TV before; check quickly)

| # | Test | Expected |
|---|---|---|
| 9.1 | 4K HEVC TrueHD (`thd-20s.mkv`) | TV decoder, Dolby Vision 7→8.1, 0 dropped |
| 9.2 | `dv81.mkv` | TV shows its Dolby Vision badge |
| 9.3 | Skips ±10 s on `two-audio.mkv` and `thd-20s.mkv` | Land on the keyframe before the target |
| 9.4 | Audio switch to the French AC-3 track | Plays the AC-3 track |
| 9.5 | `chapters.mkv`: Playback → Ending | Jumps; bar shows "Chapter 3 · Ending" |
| 9.6 | Speed 1.5× on `two-audio.mkv`; 3× | 1.5× plays; 3× says "too fast… playing at 2×" |
| 9.7 | `subs-srt-ass.mkv`, `subs-tx3g.mp4`, `subs-webvtt.mkv`, `pgs-dvd.mkv`, `side car.mp4` | Each subtitle kind shows; switching tracks works |
| 9.8 | `sync.mkv` | Cue label within a frame of the burned-in clock |
| 9.9 | Home, Browse with the USB drive | As before |

## 10. USB drives the TV does not share with apps ([USB-DRIVES.md](USB-DRIVES.md))

With a drive the TV does not share, such as the 1 TB exFAT disk (check with the page's three
commands). Log: `not shared with the app by the TV: /tmp/usb/sda/sda1 (/dev/sda1 … exfat …)`.

| # | Test | Expected |
|---|---|---|
| 10.1 | Without the script: Home, Browse, Music | "USB drive sda1 is connected, but the TV did not share it with apps" and "see the documentation"; log `TV mount table (/proc/1/mounts) readable` |
| 10.2 | Two disks, one with two partitions | Each unshared partition is named (sda1, sda2, sdb1) |
| 10.3 | `sh ~/pylon-usb-share.sh` while Pylon is on Home | Within about 2 s the hero shows the drive with its size; Browse lists every partition, Music finds albums, a file plays |
| 10.4 | The script before Pylon was started (after a reboot) | "Start Pylon first, then run this again"; nothing mounted |
| 10.5 | The script again; then after plugging in a second disk | Prints nothing; then `shared` only for the new disk's partitions, which appear in Pylon |
| 10.6 | `umount` the copy (page's "Removing a drive"), then eject the drive | Browse says "The drive was removed"; plugged back and the script run again, Pylon sees it |

## 11. CD/DVD drives ([USB-DRIVES.md](USB-DRIVES.md#cddvd-drives))

A USB CD/DVD drive on the TV, Settings → ROOT → Share USB drives with root on. Check with
`grep sr0 /proc/mounts` as root: `/dev/sr0:<disc id> /tmp/usb/sr0/sr0 fuse.<kind> ro,…` and its
copy in `/var/palm/jail/com.sostk.vplayer/…`.

| # | Test | Expected |
|---|---|---|
| 11.1 | Drive plugged in, no disc; Pylon on Home | Log `root USB share: CD/DVD drives: sr0, the script runs every few seconds`, then nothing; no notification; nothing mounted at `/tmp/usb/sr0/sr0` |
| 11.2 | A data DVD (UDF) put in | Within a few seconds the log has `mounted /tmp/usb/sr0/sr0 (udf)` and `shared /tmp/usb/sr0/sr0`; Home and Browse show "CD/DVD drive sr0" with the disc icon; files open |
| 11.3 | Eject with the drive's button | The tray opens; the log has `unmounted /tmp/usb/sr0/sr0`; both mounts gone; Browse says "The drive was removed" |
| 11.4 | A DVD-Video with CSS | `discfs udf: /dev/sr0: DVD-Video, CSS, decrypted` in the log; `VIDEO_TS` plays with its menus |
| 11.5 | An ISO 9660 CD (with Joliet names in Cyrillic) | `mounted … (iso)`; names readable; the eject button still works |
| 11.6 | An audio CD | `mounted … (audio)`; `track01.wav` … play in Music/Browse |
| 11.7 | Close Pylon, swap the disc, start Pylon | The first run unmounts the old disc and mounts the new one |
| 11.8 | Unplug the drive | Log `CD/DVD drives: none, the script stops`; plugged back in, `CD/DVD drives: sr0, …` again |
| 11.9 | Another webOS: as root, `<app>/dvd/bin/discfs probe /dev/sr0` with a disc in | `udf <id>`, `iso <id>` or `audio <id>`; on a TV without `/dev/fuse`, Pylon notifies once "… this TV's kernel has no FUSE (/dev/fuse): discs cannot be mounted", mounts nothing and still shares USB partitions |

## Not built yet

- Teletext pages as a viewer (subtitle pages only).
- SMB1 shares and NetBIOS discovery (libdsm does not build against glibc 2.12).
- Reading Dolby Vision configuration records and attached fonts from network files (local files
  only; the Dolby Vision RPU scan works for network files).
