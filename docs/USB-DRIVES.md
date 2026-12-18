# USB drives Pylon cannot see

The TV's own player shows a USB drive, but Pylon says "USB drive sda1 is connected, but the TV did
not share it with apps". This page explains why, and gives a script that fixes it on a **rooted**
TV (root over SSH, for example through Homebrew Channel). Without root it cannot be fixed.

## Why

Pylon, like every Developer Mode app, runs in its own "jail": a folder,
`/var/palm/jail/com.sostk.vplayer`, which the app sees as its whole file system. The TV mounts every
partition of a USB drive at `/tmp/usb/<disk>/<partition>` (`/tmp/usb/sda/sda1`, `/tmp/usb/sda/sda2`,
`/tmp/usb/sdb/sdb1`, …). The jail's `/tmp` is a plain copy of the TV's `/tmp` folder, without the
drives mounted under it. So a partition reaches Pylon only when the TV copies it into the jail
itself.

The TV does that for some drives and not for others. On an LG OLED65C1 (webOS 6.5.3), a FAT stick
was shared (driver `tfat`, `gid=5000`), but a 1 TB exFAT hard disk was not (driver `exfat`, readable
by root only). Restarting Pylon or the TV does not change it. Why the TV skips a drive is decided
inside LG's closed system services.

## Check whether you need the script

Run as root on the TV:

```sh
# 1. The partitions the TV mounted (one line each: sda1, sda2, sdb1, ...)
grep ' /tmp/usb/' /proc/mounts
# 2. Their copies in Pylon's jail
grep ' /var/palm/jail/com.sostk.vplayer/tmp/usb/' /proc/mounts
# 3. What Pylon sees in the partition
ls /var/palm/jail/com.sostk.vplayer/tmp/usb/sda/sda1
```

**The script is needed** when command 1 lists a partition, command 2 prints nothing for it, and
command 3 shows an empty folder:

```
# grep ' /tmp/usb/' /proc/mounts
/dev/sda1 /tmp/usb/sda/sda1 exfat rw,noatime,nodiratime,fmask=0022,dmask=0022,... 0 0
# grep ' /var/palm/jail/com.sostk.vplayer/tmp/usb/' /proc/mounts
# ls /var/palm/jail/com.sostk.vplayer/tmp/usb/sda/sda1
#
```

**All is well** (the TV shared the drive itself, or the script has run) when every line of
command 1 has a line in command 2 for the same partition, and command 3 lists the drive's files:

```
/dev/sda1 /var/palm/jail/com.sostk.vplayer/tmp/usb/sda/sda1 exfat rw,noatime,... 0 0
```

If command 3 says `No such file or directory`, Pylon has not been started since the TV was switched
on: its jail is made at its first start. Start Pylon, then check again.

## Automatic: Settings → Share USB drives with root

On a rooted TV with Homebrew Channel, Pylon can run the script below by itself. Turn on
**Settings → ROOT → Share USB drives with root** (off by default). While it is on, Pylon looks for
partitions the TV mounted but did not share every couple of seconds. For each new one it asks Homebrew
Channel's root service (`luna://org.webosbrew.hbchannel.service/exec`) once to run the copy that
comes in the package, from Pylon's own folder and with Pylon's own jail as the argument:

```
/bin/sh '/media/developer/apps/usr/palm/applications/com.sostk.vplayer/scripts/usb-mount.sh' '/var/palm/jail/com.sostk.vplayer'
```

Installed through Homebrew Channel, the folder is under `/media/cryptofs/apps/` instead. While
Pylon stands in for the TV's Media Player (Settings → ROOT → Open Pylon instead of the TV's Media
Player), both the folder and the jail are Media Player's: `/usr/palm/applications/com.webos.app.mediadiscovery` and
`/var/palm/jail/com.webos.app.mediadiscovery`.

The drive then shows up within a few seconds. A partition gets one try: if the script fails (no
root, Homebrew Channel missing, a mount refused), Pylon shows a notification and does not try that
partition again until it is plugged in again or the setting is turned off and on. Drives the TV
shared itself never start the script. What happened is in Pylon's log (`root USB share: ...`).

## The script

The package carries it as `scripts/usb-mount.sh` ([app/scripts/usb-mount.sh](../app/scripts/usb-mount.sh)),
which also takes another app's jail as its argument (`/var/palm/jail/<app id>`, nothing else) and
exits with an error when the jail is not there yet or a mount fails. To run it by hand, save it on
the TV as `pylon-usb-share.sh` (plain POSIX sh for the TV's BusyBox shell). It mounts a copy of
every partition the TV mounted into Pylon's jail, unless one is already there, and exits.

```sh
#!/bin/sh
# Pylon USB share: mounts into Pylon's jail every USB partition the TV mounted but did not share
# with apps. Run it as root after Pylon has started; running it again changes nothing.

JAIL=/var/palm/jail/com.sostk.vplayer   # Pylon's app jail, made when Pylon starts

if ! mountpoint -q "$JAIL/tmp"; then
    echo "Start Pylon first, then run this again"
    exit 1
fi

# Every /tmp/usb/<disk>/<partition> the TV has mounted (sda1, sda2, sdb1, ...) that the jail lacks.
for part in $(awk '$2 ~ "^/tmp/usb/[^/]+/[^/]+$" && $3 != "tmpfs" { print $2 }' /proc/mounts); do
    if ! mountpoint -q "$JAIL$part"; then
        mkdir -p "$JAIL$part"
        mount -o bind "$part" "$JAIL$part" && echo "shared $part"
    fi
done
```

## Run

1. Copy the script into root's home folder on the TV (not `/tmp`, which apps can write to):
   `scp pylon-usb-share.sh root@<TV address>:` from a computer, or on the TV
   `cat > ~/pylon-usb-share.sh`, paste the script, then press Ctrl+D.
2. Start Pylon, then run `sh ~/pylon-usb-share.sh`. It prints `shared /tmp/usb/sda/sda1` for each
   partition, and Pylon shows the drive within a couple of seconds.
3. Run it again after plugging in another drive. Running it when nothing is missing prints nothing.

It has to run after Pylon has started: Pylon's jail is made at its first start after the TV is
switched on. Run from `/var/lib/webosbrew/init.d` at boot, it finds no jail yet and does nothing.

## Removing a drive

Pylon's copy keeps the drive in use, and Pylon goes on showing it. Before ejecting or pulling out a
drive, remove the copy of each of its partitions:

```sh
umount /var/palm/jail/com.sostk.vplayer/tmp/usb/sda/sda1
```

Otherwise the copy stays until the TV restarts.

## CD/DVD drives

The TV sees a USB CD/DVD drive (`/dev/sr0`) but mounts no disc: its kernel reads no CD or DVD file
system. With **Share USB drives with root** on, Pylon's script mounts the disc itself, read only,
through the kernel's FUSE (`/dev/fuse`), at `/tmp/usb/sr0/sr0`, and shares it like a USB partition.
Pylon shows it as "CD/DVD drive sr0".

| Disc | Read by (the package's `dvd/bin/`) | In Pylon |
|---|---|---|
| Data DVD or CD in UDF, DVD-Video, UDF bridge | `discfs udf` (libudfread) | the disc's files; a `VIDEO_TS` folder plays with its menus |
| ISO 9660 CD or DVD (Joliet, Rock Ridge) | `fuseiso` | the disc's files |
| Audio CD | `discfs cdda` (libcdio) | `track01.wav`, `track02.wav`, … |

- **DVD-Video with CSS**: `discfs udf` decrypts the VOB files with libdvdcss, so the `VIDEO_TS` folder
  plays like a copy of the disc. A drive set to another region than the disc's reads nothing.
- **Disc in, disc out**: the kernel does not watch the drive for discs, and Pylon cannot see
  `/dev/sr0` from its jail. So while a drive is plugged in (`/proc/diskstats` lists `sr0` with or
  without a disc), Pylon runs the script again about 2 s after each run: it mounts a new disc and
  unmounts one that left the drive, Pylon's copy first. The log says when a drive comes or goes
  (`root USB share: CD/DVD drives: sr0, the script runs every few seconds`) and shows only the runs
  that do something (`mounted /tmp/usb/sr0/sr0 (udf)`, `unmounted /tmp/usb/sr0/sr0`); a failure is
  notified once per drive.
- **Eject** with the drive's button: the tray is never locked. Pylon then shows "The drive was
  removed" within a few seconds.
- **While Pylon is closed** nothing watches the drive: a disc ejected then stays mounted (reading it
  fails) until Pylon starts again, and a disc put in then is mounted at Pylon's start.
- A disc another program mounted at `/tmp/usb/sr0/sr0` (such as WebOCU DVD) is left to it; the script
  only shares it.
- **What the TV needs**: a kernel with FUSE (`/dev/fuse`) and the CD/DVD driver (`/dev/sr0`).
  `discfs` is linked statically and uses no library of the TV's; `fuseiso` uses the TV's glib and C
  library, as Pylon does. On a TV without FUSE the notification says so: "this TV's kernel has no
  FUSE (/dev/fuse): discs cannot be mounted". On another firmware, as root,
  `<app>/dvd/bin/discfs probe /dev/sr0` shows whether the drive and the disc can be read
  (`udf <id>`, `iso <id>`, `audio <id>`, `none`, `open`).

The programs come with the package (`dvd/bin/`, licences in `dvd/README.txt`), so discs need the
package's script: the copy above, saved by hand, leaves drives alone. By hand, as root, after Pylon
has started:

```sh
sh /media/developer/apps/usr/palm/applications/com.sostk.vplayer/scripts/usb-mount.sh
```

## Limits

- A drive the TV mounted for root only (like the exFAT disk above) can be read but not written:
  Pylon cannot save snapshots or playlists onto it. A copy cannot change that.
- Made for the Developer Mode jails of webOS 6. On other firmware, check with the commands above
  first.
