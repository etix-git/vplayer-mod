#!/bin/sh
# Pylon opens instead of the TV's Media Player. Run as root.
#
#   default-player.sh on       turn it on, also at every TV start (again after Pylon is reinstalled)
#   default-player.sh off      the TV's own Media Player again
#   default-player.sh status   show what is in place
#
# Pylon's folder is mounted read-only over Media Player's, with one file on top: Pylon's
# appinfo.json carrying Media Player's ID. Pylon itself is untouched. Media Player's ID also gets
# Pylon's Luna role and access to Pylon's settings. SAM restarts to read the app again, which
# closes every open app; Pylon opens again if it was open. The mount lasts until the TV restarts;
# an entry in Homebrew Channel's init.d runs "on" again at every start.

PYLON=com.sostk.vplayer
PLAYER=com.webos.app.mediadiscovery
PYLON_DIR=/media/developer/apps/usr/palm/applications/$PYLON
PLAYER_DIR=/usr/palm/applications/$PLAYER
ID_FILE_DIR=/tmp/pylon-default-player   # holds the appinfo.json with Media Player's ID
BOOT_ENTRY=/var/lib/webosbrew/init.d/80-pylon-default-player
LOG=/tmp/pylon-default-player.log
ROLES=/var/palm/ls2-dev/roles
LUNA_DEV=/var/luna-service2-dev

fail() { echo "error: $*" >&2; exit 1; }
luna() { luna-send -n 1 -w 5000 "$@" </dev/null 2>&1; }

replaced() { awk -v d="$PLAYER_DIR" '$2 == d { found = 1 } END { exit !found }' /proc/mounts; }

pylon_open() { pgrep -f "applications/($PYLON|$PLAYER)/vplayer" >/dev/null; }

close_player() {
    luna luna://com.webos.applicationManager/closeByAppId "{\"id\":\"$PLAYER\"}" >/dev/null
    i=0
    while pgrep -f "applications/$PLAYER/vplayer" >/dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
}

unmount_player() {
    while replaced; do umount "$PLAYER_DIR" 2>/dev/null || umount -l "$PLAYER_DIR" || fail "cannot unmount $PLAYER_DIR"; done
}

mount_pylon() {
    mkdir -p "$ID_FILE_DIR"
    sed "s|\"id\": *\"$PYLON\"|\"id\": \"$PLAYER\"|" "$PYLON_DIR/appinfo.json" > "$ID_FILE_DIR/appinfo.json"
    grep -q "\"id\": \"$PLAYER\"" "$ID_FILE_DIR/appinfo.json" || fail "cannot put the ID in appinfo.json"
    mount -t overlay pylon-default-player -o "ro,lowerdir=$ID_FILE_DIR:$PYLON_DIR" "$PLAYER_DIR" ||
        fail "cannot mount Pylon over $PLAYER_DIR"
}

# Luna knows an app by its executable's path: Pylon's role, for the path under Media Player's folder.
allow_luna() {
    for kind in pub prv; do
        sed -e "s|\"exeName\": *\"$PYLON_DIR/|\"exeName\":\"$PLAYER_DIR/|" \
            -e "s|\"allowedNames\": *\[|&\"$PLAYER\",\"$PLAYER-*\",|" \
            -e "s|\"permissions\": *\[|&{\"service\":\"$PLAYER\",\"outbound\":[\"*\"],\"inbound\":[]},{\"service\":\"$PLAYER-*\",\"outbound\":[\"*\"],\"inbound\":[]},|" \
            "$ROLES/$kind/$PYLON.json" > "$ROLES/$kind/pylon-default-player.json" || fail "no Luna role of Pylon's ($kind)"
    done
    mkdir -p "$LUNA_DEV/client-permissions.d" "$LUNA_DEV/manifests.d"
    echo "{\"$PYLON\":[\"public\"],\"$PLAYER\":[\"public\"],\"$PLAYER-*\":[\"public\"]}" \
        > "$LUNA_DEV/client-permissions.d/pylon-default-player.json"
    echo "{\"id\":\"pylon-default-player\",\"version\":\"1.0.0\",\"roleFilesPub\":[\"$ROLES/pub/pylon-default-player.json\"],\"roleFilesPrv\":[\"$ROLES/prv/pylon-default-player.json\"],\"clientPermissionFiles\":[\"$LUNA_DEV/client-permissions.d/pylon-default-player.json\"]}" \
        > "$LUNA_DEV/manifests.d/pylon-default-player.json"
    ls-control scan-volatile-dirs >/dev/null 2>&1 || echo "warning: ls-control scan-volatile-dirs failed" >&2
}

# Pylon's settings (its DB8 kind) open to Media Player's ID too, asked as Pylon.
allow_settings() {
    ops='{"read":"allow","create":"allow","update":"allow","delete":"allow"}'
    luna -a "$PYLON" luna://com.palm.db/putPermissions \
        "{\"permissions\":[{\"type\":\"db.kind\",\"object\":\"$PYLON.kv:1\",\"caller\":\"$PLAYER\",\"operations\":$ops}]}" |
        grep -q '"returnValue":true' || echo "warning: DB8 refused: Media Player keeps settings of its own" >&2
}

# Homebrew Channel runs init.d at every TV start: "on" again there, in the background (SAM takes a while).
add_boot_entry() {
    [ -d "$(dirname "$BOOT_ENTRY")" ] || { echo "warning: no Homebrew Channel init.d: on until the TV restarts" >&2; return; }
    script="$PYLON_DIR/scripts/default-player.sh"
    printf '#!/bin/sh\n[ -f %s ] && /bin/sh %s on </dev/null >%s 2>&1 &\n' "$script" "$script" "$LOG" > "$BOOT_ENTRY"
    chmod 755 "$BOOT_ENTRY"
}

restart_sam() {
    was_open=0
    pylon_open && was_open=1
    echo "restarting SAM"
    systemctl restart sam || fail "cannot restart SAM"
    i=0
    until luna luna://com.webos.applicationManager/getAppInfo "{\"id\":\"$PLAYER\"}" | grep -q '"returnValue":true'; do
        [ $i -lt 30 ] || fail "SAM does not answer after 30 s"
        sleep 1
        i=$((i + 1))
    done
    [ $was_open -eq 1 ] || return 0
    i=0
    until reply=$(luna luna://com.webos.applicationManager/launch "{\"id\":\"$PYLON\"}") &&
        echo "$reply" | grep -q '"returnValue":true'; do
        [ $i -lt 20 ] || { echo "warning: Pylon did not open again: $reply" >&2; return 0; }
        sleep 1
        i=$((i + 1))
    done
    echo "Pylon opened again"
}

turn_on() {
    [ -x "$PYLON_DIR/vplayer" ] || fail "Pylon is not installed in $PYLON_DIR"
    allow_luna
    allow_settings
    add_boot_entry
    if replaced; then
        # Already on: mounted again, so a reinstalled Pylon's new files are seen. SAM knows the app.
        close_player
        unmount_player
        mount_pylon
        echo "on: mounted again"
        return
    fi
    close_player
    mount_pylon
    restart_sam
    echo "on: Media Player opens Pylon"
}

turn_off() {
    rm -f "$BOOT_ENTRY"
    replaced || { echo "off: Media Player is the TV's own"; return; }
    close_player
    unmount_player
    restart_sam
    echo "off: Media Player is the TV's own again"
}

show_status() {
    if replaced; then echo "on: $(awk -v d="$PLAYER_DIR" '$2 == d { print $3 }' /proc/mounts) over $PLAYER_DIR"; else echo "off"; fi
    if [ -f "$BOOT_ENTRY" ]; then echo "at every TV start: $BOOT_ENTRY"; else echo "not at TV start"; fi
    luna luna://com.webos.applicationManager/getAppInfo "{\"id\":\"$PLAYER\"}" |
        tr ',' '\n' | grep -E '"(title|type|main)":' | tr -d '{}'
}

[ "$(id -u)" -eq 0 ] || fail "run this as root"
case "$1" in
    on) turn_on ;;
    off) turn_off ;;
    status) show_status ;;
    *) echo "usage: $0 on | off | status" >&2; exit 2 ;;
esac
