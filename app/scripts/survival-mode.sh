#!/bin/sh
# Pylon survival mode (Settings → Root): the TV's memory manager (memchute) closes apps to make room for
# the one starting, Pylon among the first, picture in picture too. Its own inputs and AirPlay go last:
# "on" mounts a copy of its settings with the given apps first in those lists over them, "off" takes the
# copy away, and memchute restarts to read them. Each does nothing when the TV is that way already. The
# mount lasts until the TV restarts; Pylon runs "on" again at its start while the setting is on, with
# Media Player's ID too while Pylon opens instead of it (default-player.sh).
#
# The copy is made from this TV's own file, so the rest of it stays as this firmware has it: only the
# IDs go first into "InputList" and "InputListLite", however the file is spaced.
#
#   survival-mode.sh on ID...    e.g. on com.sostk.vplayer com.webos.app.mediadiscovery
#   survival-mode.sh off

CONF=/etc/palm/memorymanager-conf.json
COPY=/tmp/pylon-memorymanager-conf.json
IDS=/tmp/pylon-memorymanager-ids   # the IDs in the copy mounted now

fail() { echo "error: $*" >&2; exit 1; }
usage() { echo "usage: $0 on ID... | off" >&2; exit 2; }
mounted() { grep -q " $CONF " /proc/mounts; }

case "$1" in
    on)
        shift
        [ $# -gt 0 ] || usage
        list=
        for id; do
            case "$id" in "" | *[!A-Za-z0-9._-]*) fail "not an app ID: $id" ;; esac
            list="$list\"$id\","
            last=$id
        done
        if mounted; then
            [ "$(cat "$IDS" 2>/dev/null)" = "$*" ] && exit 0
            umount "$CONF" || fail "cannot take the old copy off $CONF"   # other IDs: made again
        fi
        [ -f "$CONF" ] || fail "no $CONF on this TV"
        # The IDs first in each list, without the last comma in an empty one ("[]").
        sed -E -e "s/(\"InputList(Lite)?\"[[:space:]]*:[[:space:]]*\[)/\1$list/g" \
            -e "s/\"$last\",([[:space:]]*\])/\"$last\"\1/g" "$CONF" > "$COPY" || fail "cannot write $COPY"
        cmp -s "$CONF" "$COPY" && fail "no InputList in $CONF"
        mount --bind "$COPY" "$CONF" || fail "cannot mount $COPY over $CONF"
        echo "$*" > "$IDS"
        systemctl restart memchute || { umount "$CONF"; rm -f "$IDS"; fail "memchute did not restart, $CONF left as it was"; }
        ;;
    off)
        mounted || exit 0
        umount "$CONF" || fail "cannot take the copy off $CONF"
        rm -f "$IDS"
        systemctl restart memchute || fail "memchute did not restart"
        ;;
    *)
        usage
        ;;
esac
