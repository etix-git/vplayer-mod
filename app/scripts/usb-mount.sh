#!/bin/sh
# Pylon USB share: mounts into Pylon's jail every USB partition the TV mounted but did not share
# with apps (docs/USB-DRIVES.md). Run as root after Pylon has started; running it again changes
# nothing. Pylon runs it through Homebrew Channel's root service when Settings → "Share USB drives
# with root" is on; it can also be run by hand over SSH.

JAIL=/var/palm/jail/com.sostk.vplayer   # Pylon's app jail, made when Pylon starts

if ! mountpoint -q "$JAIL/tmp"; then
    echo "Start Pylon first, then run this again"
    exit 0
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
