#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Screenshots of the main screens from a host build, driven by scripted remote keys.
#   tools/host-shots.sh OUT_DIR [SAMPLE_FOLDER]
# SAMPLE_FOLDER is shown as an extra "drive" (VPLAYER_EXTRA_ROOT). Needs ./build.sh first.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out="${1:?usage: tools/host-shots.sh OUT_DIR [SAMPLE_FOLDER]}"
mkdir -p "$out"
[[ -n "${2:-}" ]] && export VPLAYER_EXTRA_ROOT="$2"

# SETTINGS='{...}' before shot: those stored settings (the rest default), in a home of the shot's own
# (the kit's file store: a header line, then the JSON). A toast_place there is also copied where main()
# reads it before the settings (toast_place.hpp).
seed_home() {  # settings-json → prints the new HOME
    local home; home=$(mktemp -d)
    python3 -I - "$home" "$1" <<'PY'
import json, os, sys, zlib
home, v = sys.argv[1], sys.argv[2].encode()
d = os.path.join(home, ".local/share/com.sostk.vplayer/kv")
os.makedirs(d, exist_ok=True)
with open(os.path.join(d, "settings.kv"), "wb") as f:
    f.write(b"WNKKV1 1 %d %08x\n" % (len(v), zlib.crc32(v)) + v)
# The copies read before the UI exists (the settings are read after it): toasts' place, the focus.
j = json.loads(v)
prefs = os.path.join(home, ".cache/com.sostk.vplayer/prefs")
copies = {}
if j.get("toast_place") is not None:
    copies["toast-place"] = "%d\n" % j["toast_place"]
if j.get("focus_colour") is not None or j.get("focus_transparency") is not None:
    copies["focus"] = "%s %d\n" % (j.get("focus_colour") or "white", j.get("focus_transparency") or 0)
for name, text in copies.items():
    os.makedirs(prefs, exist_ok=True)
    with open(os.path.join(prefs, name), "w") as f:
        f.write(text)
PY
    echo "$home"
}

shot() {  # name keys [launch-params-json]
    local home="$HOME"
    [[ -n "${SETTINGS:-}" ]] && home=$(seed_home "$SETTINGS")
    HOME="$home" SDL_VIDEODRIVER=offscreen APP_VPLAYER_KEYS="$2" APP_VPLAYER_SHOT="$out/$1.bmp" \
        timeout 60 build/host-debug/vplayer ${3:+"$3"} >"$out/$1.log" 2>&1 || echo "$1: exit $?"
    python3 -I -c "import sys; from PIL import Image; Image.open(sys.argv[1]).convert('RGB').save(sys.argv[2])" \
        "$out/$1.bmp" "$out/$1.png" && rm -f "$out/$1.bmp"
    echo "$1: $(grep -cE ' ERROR ' "$out/$1.log" || true) errors"
}

# A trailing wait@ does not hold the app open by itself (the script ends once no step is pending),
# so every list ends with a tiny wait@10 after the real one.
# Focus starts on the hero card. Up reaches the tabs (Video), Right moves along them and selects.
shot 1-home        "wait@1500,wait@10"
shot 2-home-rail   "wait@1000,Down,wait@300,Down,wait@700,wait@10"
shot 3-videos      "wait@1000,Left,wait@200,Down,Return,wait@1500,wait@10"
shot 3-browse      "wait@1000,Left,wait@200,Down,Down,Down,Return,wait@700,wait@10"
shot 4-folder      "wait@1000,Left,wait@200,Down,Down,Down,Return,wait@600,Return,wait@900,wait@10"
shot 5-network     "wait@1000,Left,wait@200,Down,Down,Down,Down,Return,wait@800,wait@10"
shot 6-settings    "wait@1000,Left,wait@200,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@900,wait@10"
shot 7-about       "wait@1000,Left,wait@200,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@600,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@900,wait@10"
shot 8-player      "wait@1500,wait@10" '{"play":"/demo/Mountain Trip (2025) 2160p.mkv"}'
shot 9-player-seek "wait@1200,Up,wait@300,Right,wait@500,wait@10" '{"play":"/demo/Mountain Trip (2025) 2160p.mkv"}'
shot 10-player-bare "wait@5500,wait@10" '{"play":"/demo/Mountain Trip (2025) 2160p.mkv"}'

# The clocks and the control bar's look (Settings → Clock; the player panel's Player tab), measured from
# the screen's edges, not the pages' safe margins.
demo='{"play":"/demo/Mountain Trip (2025) 2160p.mkv"}'
SETTINGS='{"ui_clock":{"mode":1,"right":true,"bottom":false,"margin_x":16,"margin_y":8,"size":2}}' \
    shot 20-home-clock "wait@1500,wait@10"
SETTINGS='{"clock":{"show":true,"corner":1,"margin_x":20,"margin_y":20,"size":2}}' \
    shot 21-player-clock "wait@5500,wait@10" "$demo"
SETTINGS='{"clock":{"show":true,"corner":0,"margin_x":20,"margin_y":20,"size":2},"bar_opacity":70,"bar_margin":48}' \
    shot 22-player-bar-float "wait@1500,wait@10" "$demo"
# The panel's Player tab (opened by launch parameter, focus on its first row, Opacity): the control bar
# rows, then (Down past the bar's 6 and the subtitles' 10) the clock's 5, down to Size.
panel='{"play":"/demo/Mountain Trip (2025) 2160p.mkv","panel":"player"}'
shot 23-player-panel-bar "wait@3000,wait@10" "$panel"
# The subtitles' Colour list (Down past the bar's 6 and Size, then OK): the video shows behind it.
shot 28-player-dialog-scrim "wait@3000,$(printf 'Down,%.0s' {1..7})wait@300,Return,wait@700,wait@10" "$panel"
SETTINGS='{"clock":{"show":true,"corner":0,"margin_x":20,"margin_y":20,"size":2}}' \
    shot 24-player-panel-clock "wait@3000,$(printf 'Down,%.0s' {1..20})wait@700,wait@10" "$panel"
# The picture viewer's panel (Down shows it), as the player's bar: a band at the screen's edge.
pics="$out/pictures"
mkdir -p "$pics"
python3 -I - "$pics" <<'PY'
import sys
from PIL import Image
for name, a, b in (("forest", (20, 70, 40), (40, 200, 60)), ("sea", (20, 60, 200), (30, 200, 210)),
                   ("sunset", (250, 120, 30), (255, 220, 40))):
    img = Image.new("RGB", (960, 540))
    px = img.load()
    for y in range(540):
        c = tuple(a[i] + (b[i] - a[i]) * y // 539 for i in range(3))
        for x in range(960):
            px[x, y] = c
    img.save(f"{sys.argv[1]}/{name}.png")
PY
VPLAYER_EXTRA_ROOT="$pics" shot 25-viewer-panel "wait@1800,Return,wait@1200,Down,wait@800,wait@10" "{\"browse\":\"$pics\"}"
# Where toasts show (Settings → Notification position), 24 px from the screen's edges: picking another
# place says it applies from the next start, in the place this run started with.
settings_open="wait@1000,Left,wait@200,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@900"
settings_row="$settings_open,Right,Down,Down,Down,Down"
SETTINGS='{"toast_place":6}' shot 26-toast-top-right "$settings_row,Left,wait@500,wait@10"
SETTINGS='{"toast_place":2}' shot 27-toast-bottom-left "$settings_row,Left,wait@500,wait@10"
# The main screen's clock shows on Settings too.
SETTINGS='{"ui_clock":{"mode":1,"right":true,"bottom":false,"margin_x":16,"margin_y":8,"size":2}}' \
    shot 29-settings-clock "$settings_open,wait@10"
# The control bar's sizes: the smallest, half, and 70 % (100 %, the first look, is 21).
SETTINGS='{"bar_scale":50}' shot 30-player-bar-50 "wait@1500,wait@10" "$demo"
SETTINGS='{"bar_scale":70}' shot 31-player-bar-70 "wait@1500,wait@10" "$demo"
# Another focus colour (Settings → Focus colour): the panel's focused row and tab.
SETTINGS='{"focus_colour":"yellow"}' shot 32-focus-yellow "wait@3000,wait@10" "$panel"
# A queue row's five buttons in Russian, in two rows (they ran off the dialog in one).
queue='{"play":"/demo/Mountain Trip (2025) 2160p.mkv","queue":[{"url":"/demo/Mountain Trip (2025) 2160p.mkv","title":"Mountain Trip"},{"url":"/demo/Second.mkv","title":"Second"},{"url":"/demo/Third.mkv","title":"Third"}],"panel":"queue"}'
SETTINGS='{"ui_language":"ru"}' shot 33-queue-menu-ru "wait@3000,Down,Down,Down,wait@200,Return,wait@700,wait@10" "$queue"
# The Info tab with a long file name: shortened in the middle, clear of its label.
shot 34-info-long-name "wait@3000,wait@10" '{"play":"/demo/The.Very.Long.Release.Name.Of.A.Film.2025.2160p.UHD.BluRay.REMUX.HDR.DV.HEVC.Atmos-GROUP.mkv","panel":"info"}'
# A dark focus colour: white text and the white icons on it (the rail's Home), on the main screen.
SETTINGS='{"focus_colour":"dark-blue"}' shot 35-focus-dark-blue "wait@1500,wait@10"
# The focus 40 % transparent (Settings → Focus transparency), on the Focus colour row.
SETTINGS='{"focus_transparency":40}' shot 36-focus-transparent "$settings_open,Right,Down,Down,wait@500,wait@10"
# The 24 focus colours (Settings → Focus colour, OK): a list that scrolls.
shot 37-focus-colour-list "$settings_open,Right,Down,Down,wait@200,Return,wait@700,wait@10"
# The play button's colour (the player panel's Player tab): none, as the other buttons, and the theme's
# accent (white, the default, is 8).
SETTINGS='{"play_colour":0}' shot 38-player-play-none "wait@1500,wait@10" "$demo"
SETTINGS='{"play_colour":2}' shot 39-player-play-theme "wait@1500,wait@10" "$demo"
# The panel's tabs (its Player tab, "Tabs"): icons alone, the panel narrower (the rows focused: the
# selected tab's icon in the accent), and icons with text (Up onto the tab: the focused one's icon).
SETTINGS='{"panel_tabs":1}' shot 40-player-panel-icons "wait@3000,wait@10" "$panel"
SETTINGS='{"panel_tabs":2}' shot 41-player-panel-icons-text "wait@3000,Up,wait@500,wait@10" "$panel"
# Changed in the open panel: its last row but Reset ("Tabs", past 27 others), Right to Icons.
shot 43-player-panel-tabs-row "wait@3000,$(printf 'Down,%.0s' {1..28})wait@300,Right,wait@700,wait@10" "$panel"
# Previous/next show for a queue of several files (one file, as 8: none).
queue_bar='{"play":"/demo/Mountain Trip (2025) 2160p.mkv","queue":[{"url":"/demo/Mountain Trip (2025) 2160p.mkv","title":"Mountain Trip"},{"url":"/demo/Second.mkv","title":"Second"}]}'
shot 42-player-queue-bar "wait@1500,wait@10" "$queue_bar"
