#!/bin/sh
# Pylon USB share: mounts into Pylon's jail every USB partition the TV mounted but did not share
# with apps, and the disc in each CD/DVD drive (docs/USB-DRIVES.md). Run as root after Pylon has
# started; running it again changes nothing. Pylon runs it through Homebrew Channel's root service
# when Settings → "Share USB drives with root" is on, passing its own jail (another one when it
# stands in for a system app, scripts/default-player.sh), and every few seconds while a CD/DVD drive
# is plugged in; it can also be run by hand over SSH, without an argument.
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

# CD/DVD drives. The TV's kernel reads no CD or DVD file system, so the disc in each drive is mounted
# here, read only, through the TV's FUSE at /tmp/usb/srN/srN, which the loop below then shares like
# a USB partition; a disc that left its drive is unmounted. The programs come with Pylon's package
# (dvd/bin: discfs, fuseiso; dvd/README.txt). A disc another program mounted there is left to it.
DISC="$(dirname "$0")/../dvd/bin/discfs"

mount_disc() {   # kind device mount_point name: the name /proc/mounts shows for it
    [ -c /dev/fuse ] || { echo "this TV's kernel has no FUSE (/dev/fuse): discs cannot be mounted" >&2; return 1; }
    case $1 in
        udf)   "$DISC" udf "$2" "$3" -o "allow_other,fsname=$4" ;;
        iso)   "$(dirname "$DISC")/fuseiso" -n -c UTF-8 "$2" "$3" -o "allow_other,ro,fsname=$4" &&
               "$DISC" unlock "$2" ;;      # fuseiso locks the tray: the eject button must work
        audio) "$DISC" cdda "$2" "$3" -o "allow_other,fsname=$4" ;;
    esac
}

for dev in /dev/sr*; do
    [ -b "$dev" ] && [ -x "$DISC" ] || continue
    name=${dev#/dev/}
    disc=/tmp/usb/$name/$name
    probe=$("$DISC" probe "$dev")        # "<kind> <disc id>"; kind: udf iso audio, or data none open busy
    kind=${probe%% *}
    ours="$dev:${probe#* }"              # our name for this disc in /proc/mounts: drive and disc id
    [ "$kind" = busy ] && continue       # the drive is still reading the disc in: next time

    case $(awk -v d="$disc" '$2 == d { print $1 }' /proc/mounts) in
        "") ;;                           # nothing mounted
        "$ours") continue ;;             # this disc, mounted
        "$dev":*)                        # ours, but that disc left: the apps' copies first, then it
            for copy in $(awk -v d="$disc" '$2 ~ "^/var/palm/jail/[^/]+" d "$" { print $2 }' /proc/mounts); do
                umount -l "$copy"
            done
            umount -l "$disc" && echo "unmounted $disc" ;;
        *) continue ;;                   # another program's
    esac

    case $kind in
        udf | iso | audio)
            mkdir -p "$disc"
            if mount_disc "$kind" "$dev" "$disc" "$ours"; then
                echo "mounted $disc ($kind)"
            else
                echo "could not mount the $kind disc in $name" >&2
                failed=$((failed + 1))
            fi ;;
    esac
done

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
