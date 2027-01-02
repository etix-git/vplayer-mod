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
> The original project's README: [Native-Webos/vplayer](https://github.com/Native-Webos/vplayer#readme).
