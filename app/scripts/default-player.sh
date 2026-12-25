#!/bin/sh
# Pylon opens instead of the TV's Media Player. Run as root.
#
#   default-player.sh          turn it on, in the background, output in $LOG (what the init.d link runs)
#   default-player.sh on       the same in the foreground (Pylon's Settings toggle)
#   default-player.sh off      the TV's own Media Player again
#
# Pylon's folder is mounted read-only over Media Player's, with one file on top: Pylon's
# appinfo.json carrying Media Player's ID. Pylon itself is untouched. Media Player's ID also gets
# Pylon's Luna role and access to Pylon's settings. SAM restarts to read the app again, which
# closes every open app, Pylon too. The mount lasts until the TV restarts;
# a link to this script in Homebrew Channel's init.d turns it on again at every start.

PYLON=com.sostk.vplayer
PLAYER=com.webos.app.mediadiscovery
PYLON_DIR=/media/developer/apps/usr/palm/applications/$PYLON
PLAYER_DIR=/usr/palm/applications/$PLAYER
ID_FILE_DIR=/tmp/pylon-default-player   # holds the appinfo.json with Media Player's ID
BOOT_ENTRY=/var/lib/webosbrew/init.d/80_pylon_default_player
LOG=/tmp/pylon-default-player.log
ROLES=/var/palm/ls2-dev/roles
LUNA_DEV=/var/luna-service2-dev
SAM_PROCS=/sys/fs/cgroup/systemd/system.slice/sam.service/cgroup.procs

fail() { echo "error: $*" >&2; exit 1; }
luna() { luna-send -n 1 -w 5000 "$@" </dev/null 2>&1; }

# luna with the arguments after $1, once a second until it answers "returnValue":true, at most $1 times.
luna_ok() {
    n=$1
    shift
    until luna "$@" | grep -q '"returnValue":true'; do
        n=$((n - 1))
        [ $n -gt 0 ] || return 1
        sleep 1
    done
}

replaced() { awk -v d="$PLAYER_DIR" '$2 == d { found = 1 } END { exit !found }' /proc/mounts; }

# Media Player closed, then nothing mounted over its folder.
unmount_player() {
    luna luna://com.webos.applicationManager/closeByAppId "{\"id\":\"$PLAYER\"}" >/dev/null
    i=0
    while pgrep -f "applications/$PLAYER/vplayer" >/dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
    while replaced; do umount "$PLAYER_DIR" 2>/dev/null || umount -l "$PLAYER_DIR" || fail "cannot unmount $PLAYER_DIR"; done
}

# SAM reads the apps again; it closes them all, Pylon too.
# systemd sends SIGTERM to everything in SAM's cgroup and starts SAM again once the cgroup is empty.
# SAM quits within milliseconds, but the TV's AirPlay ignores SIGTERM: systemd would wait 90 s for it,
# and no key works meanwhile. So as soon as the old SAM is gone, what is left of it gets SIGKILL.
# Not before: a live SAM would start AirPlay again. Only processes there before the restart are
# killed, never the new SAM's. airplay.service starts AirPlay again by itself.
restart_sam() {
    echo "restarting SAM"
    old=$(cat "$SAM_PROCS")
    main=$(systemctl show -p MainPID --value sam)
    systemctl restart --no-block sam || fail "cannot restart SAM"
    i=0
    while [ -d "/proc/${main:-0}" ] && [ $i -lt 20 ]; do sleep 0.5; i=$((i + 1)); done
    if [ -d "/proc/${main:-0}" ]; then
        echo "the old SAM still runs after 10 s: left to systemd"
    else
        for pid in $old; do
            grep -qx "$pid" "$SAM_PROCS" || continue
            echo "SIGKILL to $(cat "/proc/$pid/comm" 2>/dev/null) ($pid): it ignored SIGTERM"
            kill -9 "$pid"
        done
    fi
    luna_ok 30 luna://com.webos.applicationManager/getAppInfo "{\"id\":\"$PLAYER\"}" || fail "SAM does not answer after 30 s"
}

turn_on() {
    [ -x "$PYLON_DIR/vplayer" ] || fail "Pylon is not installed in $PYLON_DIR"

    # Luna knows an app by its executable's path: Pylon's role, for the path under Media Player's folder.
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

    # Pylon's settings (its DB8 kind) open to Media Player's ID too, asked as Pylon.
    luna_ok 1 -a "$PYLON" luna://com.palm.db/putPermissions \
        "{\"permissions\":[{\"type\":\"db.kind\",\"object\":\"$PYLON.kv:1\",\"caller\":\"$PLAYER\",\"operations\":{\"read\":\"allow\",\"create\":\"allow\",\"update\":\"allow\",\"delete\":\"allow\"}}]}" ||
        echo "warning: DB8 refused: Media Player keeps settings of its own" >&2

    # Homebrew Channel's run-parts runs this link, without arguments, at every TV start.
    if [ -d "$(dirname "$BOOT_ENTRY")" ]; then
        ln -sfn "$PYLON_DIR/scripts/default-player.sh" "$BOOT_ENTRY"
    else
        echo "warning: no Homebrew Channel init.d: on until the TV restarts" >&2
    fi

    # Already on: mounted again, so a reinstalled Pylon's new files are seen. SAM knows the app.
    was_on=0
    replaced && was_on=1
    unmount_player
    mkdir -p "$ID_FILE_DIR"
    sed "s|\"id\": *\"$PYLON\"|\"id\": \"$PLAYER\"|" "$PYLON_DIR/appinfo.json" > "$ID_FILE_DIR/appinfo.json"
    grep -q "\"id\": \"$PLAYER\"" "$ID_FILE_DIR/appinfo.json" || fail "cannot put the ID in appinfo.json"
    mount -t overlay pylon-default-player -o "ro,lowerdir=$ID_FILE_DIR:$PYLON_DIR" "$PLAYER_DIR" ||
        fail "cannot mount Pylon over $PLAYER_DIR"
    [ $was_on -eq 1 ] && { echo "on: mounted again"; return; }
    restart_sam
    echo "on: Media Player opens Pylon"
}

[ "$(id -u)" -eq 0 ] || fail "run this as root"
case "$1" in
    # In the background: at the TV's start run-parts waits for each script, and SAM takes a while.
    "") turn_on </dev/null >"$LOG" 2>&1 & ;;
    on) turn_on ;;
    off)
        rm -f "$BOOT_ENTRY"
        replaced || { echo "off: Media Player is the TV's own"; exit 0; }
        unmount_player
        restart_sam
        echo "off: Media Player is the TV's own again"
        ;;
    *) echo "usage: $0 [on | off]" >&2; exit 2 ;;
esac
