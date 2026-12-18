// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs cdda (discfs.c): an audio CD as a read-only FUSE file system, one WAV file per audio
 * track (track01.wav, track02.wav, ...), for scripts/usb-mount.sh. Glue only: the CD access is
 * libcdio's, the FUSE side libfuse 2.9's.
 *
 *   discfs cdda <device> <mountpoint> [FUSE options: -f, -d, -o allow_other,fsname=...]
 *
 * libcdio opens the drive with O_NONBLOCK, so the tray stays unlocked. A sector that cannot be
 * read after a retry is played as silence (and logged) rather than failing the whole read: a
 * scratch then clicks instead of stopping the player. Exit 2: no audio tracks on the disc.
 */
#define FUSE_USE_VERSION 26
#define _GNU_SOURCE
#include "discfs.h"

#include <cdio/cdio.h>
#include <errno.h>
#include <fcntl.h>
#include <fuse.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define RAW CDIO_CD_FRAMESIZE_RAW /* 2352 bytes: 1/75 s of 44.1 kHz 16-bit stereo */
#define WAV_HEADER 44
#define CHUNK 27 /* sectors per drive read, about 62 KiB */

struct track {
    char name[16];
    lsn_t start;
    uint32_t sectors;
    unsigned char header[WAV_HEADER];
};

static CdIo_t *cdio;
static struct track tracks[CDIO_CD_MAX_TRACKS];
static int ntracks;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char sbuf[CHUNK * RAW];
static time_t mount_time;
static const char *device;

static void le32(unsigned char *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static void le16(unsigned char *p, uint16_t v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static void make_header(struct track *t)
{
    uint32_t data = t->sectors * RAW;
    unsigned char *h = t->header;
    memcpy(h, "RIFF", 4);
    le32(h + 4, 36 + data);
    memcpy(h + 8, "WAVEfmt ", 8);
    le32(h + 16, 16);     /* fmt chunk size */
    le16(h + 20, 1);      /* PCM */
    le16(h + 22, 2);      /* channels */
    le32(h + 24, 44100);  /* sample rate */
    le32(h + 28, 176400); /* byte rate */
    le16(h + 32, 4);      /* block align */
    le16(h + 34, 16);     /* bits per sample */
    memcpy(h + 36, "data", 4);
    le32(h + 40, data);
}

static uint64_t wav_size(const struct track *t)
{
    return WAV_HEADER + (uint64_t)t->sectors * RAW;
}

static struct track *find(const char *path)
{
    if (*path == '/')
        path++;
    for (int i = 0; i < ntracks; i++)
        if (!strcmp(tracks[i].name, path))
            return &tracks[i];
    return NULL;
}

/* count sectors from lsn into sbuf; one retry, then sector by sector, silence where that fails */
static void read_sectors(lsn_t lsn, uint32_t count)
{
    if (cdio_read_audio_sectors(cdio, sbuf, lsn, count) == DRIVER_OP_SUCCESS)
        return;
    if (cdio_read_audio_sectors(cdio, sbuf, lsn, count) == DRIVER_OP_SUCCESS)
        return;
    for (uint32_t i = 0; i < count; i++) {
        unsigned char *p = sbuf + (size_t)i * RAW;
        if (cdio_read_audio_sectors(cdio, p, lsn + (lsn_t)i, 1) != DRIVER_OP_SUCCESS) {
            memset(p, 0, RAW);
            fprintf(stderr, "discfs cdda: sector %ld unreadable, silence\n", (long)(lsn + (lsn_t)i));
        }
    }
}

static int c_getattr(const char *path, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_atime = st->st_mtime = st->st_ctime = mount_time;
    if (!strcmp(path, "/")) {
        st->st_mode = S_IFDIR | 0555;
        st->st_nlink = 2;
        return 0;
    }
    struct track *t = find(path);
    if (!t)
        return -ENOENT;
    st->st_mode = S_IFREG | 0444;
    st->st_nlink = 1;
    st->st_size = (off_t)wav_size(t);
    st->st_blksize = RAW;
    st->st_blocks = (st->st_size + 511) / 512;
    return 0;
}

static int c_readdir(const char *path, void *buf, fuse_fill_dir_t fill, off_t off,
                     struct fuse_file_info *fi)
{
    (void)off;
    (void)fi;
    if (strcmp(path, "/"))
        return -ENOENT;
    fill(buf, ".", NULL, 0);
    fill(buf, "..", NULL, 0);
    for (int i = 0; i < ntracks; i++)
        if (fill(buf, tracks[i].name, NULL, 0))
            break;
    return 0;
}

static int c_open(const char *path, struct fuse_file_info *fi)
{
    if ((fi->flags & O_ACCMODE) != O_RDONLY)
        return -EROFS;
    if (!find(path))
        return -ENOENT;
    fi->keep_cache = 1;
    return 0;
}

static int c_read(const char *path, char *buf, size_t size, off_t off, struct fuse_file_info *fi)
{
    (void)fi;
    struct track *t = find(path);
    if (!t)
        return -ENOENT;
    uint64_t total = wav_size(t);
    if ((uint64_t)off >= total)
        return 0;
    if ((uint64_t)off + size > total)
        size = (size_t)(total - (uint64_t)off);

    size_t done = 0;
    if (off < WAV_HEADER) {
        size_t n = WAV_HEADER - (size_t)off;
        if (n > size)
            n = size;
        memcpy(buf, t->header + off, n);
        done = n;
    }
    pthread_mutex_lock(&lock);
    while (done < size) {
        uint64_t pos = (uint64_t)off + done - WAV_HEADER; /* byte in the track's audio */
        uint32_t first = (uint32_t)(pos / RAW);
        size_t within = (size_t)(pos % RAW);
        uint32_t count = (uint32_t)((within + (size - done) + RAW - 1) / RAW);
        if (count > CHUNK)
            count = CHUNK;
        if (count > t->sectors - first)
            count = t->sectors - first;
        read_sectors(t->start + (lsn_t)first, count);
        size_t n = (size_t)count * RAW - within;
        if (n > size - done)
            n = size - done;
        memcpy(buf + done, sbuf + within, n);
        done += n;
    }
    pthread_mutex_unlock(&lock);
    return (int)done;
}

static int c_statfs(const char *path, struct statvfs *sv)
{
    (void)path;
    memset(sv, 0, sizeof *sv);
    sv->f_bsize = sv->f_frsize = RAW;
    for (int i = 0; i < ntracks; i++)
        sv->f_blocks += tracks[i].sectors;
    sv->f_namemax = 255;
    sv->f_flag = ST_RDONLY;
    return 0;
}

static const struct fuse_operations ops = {
    .getattr = c_getattr,
    .readdir = c_readdir,
    .open = c_open,
    .read = c_read,
    .statfs = c_statfs,
};

static int take_device(void *data, const char *arg, int key, struct fuse_args *out)
{
    (void)data;
    (void)out;
    if (key == FUSE_OPT_KEY_NONOPT && !device) {
        device = arg;
        return 0;
    }
    return 1;
}

int cddafs_main(int argc, char **argv)
{
    struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
    if (fuse_opt_parse(&args, NULL, NULL, take_device) < 0)
        return 1;
    if (!device) {
        fprintf(stderr, "usage: discfs cdda <device> <mountpoint> [-f] [-o allow_other,...]\n");
        return 1;
    }

    cdio = cdio_open(device, DRIVER_DEVICE);
    if (!cdio) {
        fprintf(stderr, "discfs cdda: %s: cannot open the drive\n", device);
        return 1;
    }
    track_t first = cdio_get_first_track_num(cdio);
    track_t count = cdio_get_num_tracks(cdio);
    if (first == CDIO_INVALID_TRACK || count == CDIO_INVALID_TRACK) {
        fprintf(stderr, "discfs cdda: %s: no table of contents (no disc?)\n", device);
        return 2;
    }
    for (track_t t = first; t < first + count && ntracks < CDIO_CD_MAX_TRACKS; t++) {
        if (cdio_get_track_format(cdio, t) != TRACK_FORMAT_AUDIO)
            continue;
        lsn_t start = cdio_get_track_lsn(cdio, t);
        lsn_t last = cdio_get_track_last_lsn(cdio, t);
        if (start == CDIO_INVALID_LSN || last == CDIO_INVALID_LSN || last < start)
            continue;
        struct track *tr = &tracks[ntracks++];
        snprintf(tr->name, sizeof tr->name, "track%02u.wav", (unsigned)t);
        tr->start = start;
        tr->sectors = (uint32_t)(last - start + 1);
        make_header(tr);
    }
    if (!ntracks) {
        fprintf(stderr, "discfs cdda: %s: no audio tracks\n", device);
        return 2;
    }
    fprintf(stderr, "discfs cdda: %s: %d audio tracks\n", device, ntracks);
    mount_time = time(NULL);

    /* Ours first: options given on the command line (fsname) come later and win. */
    char opts[PATH_MAX + 64];
    snprintf(opts, sizeof opts, "-oro,fsname=%s,subtype=cdda", device);
    fuse_opt_insert_arg(&args, 1, opts);
    int ret = fuse_main(args.argc, args.argv, &ops, NULL);
    fuse_opt_free_args(&args);
    cdio_destroy(cdio);
    return ret;
}
