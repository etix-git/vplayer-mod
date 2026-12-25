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
place = json.loads(v).get("toast_place")
if place is not None:
    prefs = os.path.join(home, ".cache/com.sostk.vplayer/prefs")
    os.makedirs(prefs, exist_ok=True)
    with open(os.path.join(prefs, "toast-place"), "w") as f:
        f.write("%d\n" % place)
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
# rows, then (Down past the bar's 4 and the subtitles' 10) the clock's 5, down to Size.
panel='{"play":"/demo/Mountain Trip (2025) 2160p.mkv","panel":"player"}'
shot 23-player-panel-bar "wait@3000,wait@10" "$panel"
# The subtitles' Colour list (Down past the bar's 4 and Size, then OK): the video shows behind it.
shot 28-player-dialog-scrim "wait@3000,$(printf 'Down,%.0s' {1..5})wait@300,Return,wait@700,wait@10" "$panel"
SETTINGS='{"clock":{"show":true,"corner":0,"margin_x":20,"margin_y":20,"size":2}}' \
    shot 24-player-panel-clock "wait@3000,$(printf 'Down,%.0s' {1..18})wait@700,wait@10" "$panel"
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
settings_row="wait@1000,Left,wait@200,Down,Down,Down,Down,Down,Down,wait@200,Return,wait@900,Right,Down,Down"
SETTINGS='{"toast_place":6}' shot 26-toast-top-right "$settings_row,Left,wait@500,wait@10"
SETTINGS='{"toast_place":2}' shot 27-toast-bottom-left "$settings_row,Left,wait@500,wait@10"
