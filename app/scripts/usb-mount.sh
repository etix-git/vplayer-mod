#!/bin/sh
# Pylon USB share: mounts into Pylon's jail every USB partition the TV mounted but did not share
# with apps (docs/USB-DRIVES.md). Run as root after Pylon has started; running it again changes
# nothing. Pylon runs it through Homebrew Channel's root service when Settings → "Share USB drives
# with root" is on, passing its own jail (another one when it stands in for a system app,
# scripts/default-player.sh); it can also be run by hand over SSH, without an argument.
#
#   usb-mount.sh [JAIL]     JAIL: /var/palm/jail/<app id>, by default Pylon's own

JAIL="${1:-/var/palm/jail/com.sostk.vplayer}"   # the app's jail, made when the app starts

not_a_jail() {
    echo "not an app jail: $JAIL (expected /var/palm/jail/<app id>)" >&2
    exit 2
}
case "$JAIL" in
    /var/palm/jail/*/* | /var/palm/jail/ | *..*) not_a_jail ;;   # one folder under /var/palm/jail only
    /var/palm/jail/*) ;;
    *) not_a_jail ;;
esac

if ! mountpoint -q "$JAIL/tmp"; then
    echo "Start the app first, then run this again ($JAIL/tmp is not mounted)" >&2
    exit 1
fi

failed=0
# Every /tmp/usb/<disk>/<partition> the TV has mounted (sda1, sda2, sdb1, ...) that the jail lacks.
for part in $(awk '$2 ~ "^/tmp/usb/[^/]+/[^/]+$" && $3 != "tmpfs" { print $2 }' /proc/mounts); do
    if ! mountpoint -q "$JAIL$part"; then
        mkdir -p "$JAIL$part"
        if mount -o bind "$part" "$JAIL$part"; then
            echo "shared $part"
        else
            echo "could not mount $part into the jail" >&2
            failed=$((failed + 1))
        fi
    fi
done

[ "$failed" -eq 0 ]
