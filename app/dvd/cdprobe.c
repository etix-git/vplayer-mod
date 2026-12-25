// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs probe, discfs unlock (discfs.c): what is in an optical drive, for scripts/usb-mount.sh.
 *
 *   discfs probe <dev>      one line: "<kind> <id>"
 *                             kind: none | open | busy | audio | udf | iso | data
 *                             id:   a fingerprint of the disc (size + volume descriptors, or the
 *                                   TOC of an audio CD), "-" when there is no disc
 *   discfs unlock <dev>     unlocks the tray, so the eject button works while a disc is mounted
 *
 * The drive is opened with O_NONBLOCK: an open like that does not lock the tray and works for
 * audio CDs too (a plain open of an audio-only CD fails, EMEDIUMTYPE). Read only: nothing on the
 * disc or the drive changes, except the tray lock with "unlock".
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "discfs.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h> /* INT_MAX, for CDSL_CURRENT */
#include <linux/cdrom.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SECTOR 2048

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const unsigned char *c = p;
    while (n--) {
        h ^= *c++;
        h *= 1099511628211ULL;
    }
    return h;
}

/* An audio CD: the TOC (first and last track, every track's start, the lead-out) is its id. */
static int audio_id(int fd, uint64_t *h)
{
    struct cdrom_tochdr hdr;
    if (ioctl(fd, CDROMREADTOCHDR, &hdr) < 0)
        return -1;
    *h = fnv(*h, &hdr, sizeof hdr);
    for (int t = hdr.cdth_trk0; t <= hdr.cdth_trk1 + 1; t++) {
        struct cdrom_tocentry e = {0};
        e.cdte_track = t > hdr.cdth_trk1 ? CDROM_LEADOUT : t;
        e.cdte_format = CDROM_LBA;
        if (ioctl(fd, CDROMREADTOCENTRY, &e) < 0)
            return -1;
        *h = fnv(*h, &e.cdte_addr.lba, sizeof e.cdte_addr.lba);
    }
    return 0;
}

/* A data disc: sectors 16..31 hold the volume descriptors. ISO 9660 has "CD001" there, UDF has the
 * volume recognition sequence BEA01 NSR02|NSR03 TEA01 (after the ISO ones on a bridge disc, as on
 * DVD-Video). UDF wins on a bridge disc: it has the full names. */
static const char *data_kind(int fd, uint64_t *h)
{
    static unsigned char buf[16 * SECTOR];
    uint64_t size = 0;
    ioctl(fd, BLKGETSIZE64, &size);
    *h = fnv(*h, &size, sizeof size);
    ssize_t n = pread(fd, buf, sizeof buf, 16 * SECTOR);
    if (n < SECTOR)
        return NULL;
    *h = fnv(*h, buf, (size_t)n);
    int iso = 0, udf = 0;
    for (ssize_t s = 0; s + SECTOR <= n; s += SECTOR) {
        const char *id = (const char *)buf + s + 1;
        if (!memcmp(id, "NSR02", 5) || !memcmp(id, "NSR03", 5))
            udf = 1;
        else if (!memcmp(id, "CD001", 5))
            iso = 1;
    }
    return udf ? "udf" : iso ? "iso" : "data";
}

int cdprobe_main(int argc, char **argv)
{
    int unlock = !strcmp(argv[0], "unlock");
    if (argc != 2) {
        fprintf(stderr, "usage: discfs %s <device>\n", argv[0]);
        return 1;
    }
    const char *dev = argv[1];

    int fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "discfs probe: %s: %s\n", dev, strerror(errno));
        return 1;
    }
    if (unlock) {
        if (ioctl(fd, CDROM_LOCKDOOR, 0) < 0) {
            fprintf(stderr, "discfs unlock: %s: %s\n", dev, strerror(errno));
            return 1;
        }
        return 0;
    }

    int st = ioctl(fd, CDROM_DRIVE_STATUS, CDSL_CURRENT);
    if (st == CDS_NO_DISC) {
        puts("none -");
        return 0;
    }
    if (st == CDS_TRAY_OPEN) {
        puts("open -");
        return 0;
    }
    if (st == CDS_DRIVE_NOT_READY) {
        puts("busy -");
        return 0;
    }

    uint64_t h = 14695981039346656037ULL;
    int disc = ioctl(fd, CDROM_DISC_STATUS, 0);
    const char *kind = NULL;
    if (disc != CDS_AUDIO)
        kind = data_kind(fd, &h);
    /* An audio CD, or a CD-Extra whose sector 16 lies in an audio track: the tracks then. */
    if (!kind && (disc == CDS_AUDIO || disc == CDS_MIXED) && audio_id(fd, &h) == 0)
        kind = "audio";
    if (!kind) {
        /* A disc the drive cannot read yet, or no disc at all (some drives say CDS_NO_INFO). */
        puts(st == CDS_DISC_OK ? "data -" : "none -");
        return 0;
    }
    printf("%s %016llx\n", kind, (unsigned long long)h);
    return 0;
}
