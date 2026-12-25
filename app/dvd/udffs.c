// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs udf (discfs.c): a UDF disc (data DVD/CD, DVD-Video, UDF bridge) or image as a read-only
 * FUSE file system, for scripts/usb-mount.sh. Glue only: the file system is libudfread's, CSS is
 * libdvdcss's, the FUSE side libfuse 2.9's.
 *
 *   discfs udf <device|image> <mountpoint> [FUSE options: -f, -d, -o allow_other,fsname=...]
 *
 * The device is opened with O_NONBLOCK: such an open does not lock the tray, so the eject button
 * works while the disc is mounted (reads then fail, and the script unmounts the disc). Reads go
 * through our own block input (pread with 64-bit offsets), so files past 2 GiB on a DVD read on this
 * 32-bit userland too.
 *
 * A scrambled DVD-Video (CSS) in a drive: libdvdcss authenticates with the drive, which otherwise
 * reads no scrambled block at all, and the VOB files come out decrypted, as a copy of the disc's
 * VIDEO_TS folder would be. Players read them as plain files: the app's jail has no /dev/sr0.
 *
 * libudfread and libdvdcss are not thread-safe: one lock around every call into them. Exit 2: no
 * UDF file system on it.
 */
#define FUSE_USE_VERSION 26
#define _GNU_SOURCE
#include "discfs.h"

#include <dvdcss/dvdcss.h>
#include <errno.h>
#include <fcntl.h>
#include <fuse.h>
#include <limits.h>
#include <linux/cdrom.h>
#include <linux/fs.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <udfread/blockinput.h>
#include <udfread/udfread.h>
#include <unistd.h>

static udfread *udf;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static time_t mount_time;
static uint32_t disc_blocks;
static const char *device;
static int drive_fd = -1; /* the device when it is a drive (not an image), for the tray lock */

/* ---- block input: the disc, read with pread ---------------------------------------------- */

struct dev_input {
    udfread_block_input in;
    int fd;
};

static int dev_close(udfread_block_input *p)
{
    struct dev_input *d = (struct dev_input *)p;
    int r = close(d->fd);
    free(d);
    return r;
}

static uint32_t dev_size(udfread_block_input *p)
{
    (void)p;
    return disc_blocks;
}

static int dev_read(udfread_block_input *p, uint32_t lba, void *buf, uint32_t nblocks, int flags)
{
    struct dev_input *d = (struct dev_input *)p;
    (void)flags;
    size_t want = (size_t)nblocks * UDF_BLOCK_SIZE, got = 0;
    off_t at = (off_t)lba * UDF_BLOCK_SIZE;
    while (got < want) {
        ssize_t r = pread(d->fd, (char *)buf + got, want - got, at + (off_t)got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    return (int)(got / UDF_BLOCK_SIZE);
}

static udfread_block_input *dev_open(const char *path)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat st;
    uint64_t bytes = 0;
    if (fstat(fd, &st) == 0 && S_ISBLK(st.st_mode)) {
        ioctl(fd, BLKGETSIZE64, &bytes);
        drive_fd = fd;
    } else if (fstat(fd, &st) == 0) {
        bytes = (uint64_t)st.st_size;
    }
    disc_blocks = (uint32_t)(bytes / UDF_BLOCK_SIZE);
    struct dev_input *d = calloc(1, sizeof *d);
    if (!d) {
        close(fd);
        return NULL;
    }
    d->in.close = dev_close;
    d->in.read = dev_read;
    d->in.size = dev_size;
    d->fd = fd;
    return &d->in;
}

/* ---- CSS: the VOBs of a scrambled DVD-Video, through libdvdcss ----------------------------- */

#define CSS_RUN 64 /* blocks per libdvdcss read: 128 KiB, as much as FUSE asks for at once */

static dvdcss_t css;     /* set only for a scrambled DVD-Video in a drive */
static int css_key = -1; /* the block whose title key libdvdcss holds now */
static unsigned char css_buf[CSS_RUN * DVDCSS_BLOCK_SIZE];

/* A DVD-Video in a drive: libdvdcss, if the disc is scrambled. */
static void css_open(void)
{
    UDFDIR *dir = udfread_opendir(udf, "/VIDEO_TS");
    if (!dir || drive_fd < 0) {
        if (dir)
            udfread_closedir(dir);
        return;
    }
    udfread_closedir(dir);
    setenv("DVDCSS_CACHE", "off", 1); /* no key files left behind in root's home */
    css = dvdcss_open(device);
    if (css && !dvdcss_is_scrambled(css)) {
        dvdcss_close(css);
        css = NULL;
    }
    /* libdvdcss opens the drive the usual way, which locks the tray: unlock it, so the eject
     * button keeps working. */
    ioctl(drive_fd, CDROM_LOCKDOOR, 0);
    fprintf(stderr, "discfs udf: %s: DVD-Video, %s\n", device, css ? "CSS, decrypted" : "not scrambled");
}

/* The block that holds the title key for `path`, or 0: not a VOB, read it as it is. A title's VOBs
 * (VTS_nn_1.VOB, VTS_nn_2.VOB, ...) share the key at the start of the first one, as libdvdread has
 * it; a menu (VIDEO_TS.VOB, VTS_nn_0.VOB) has its own. */
static uint32_t css_key_block(const char *path, UDFFILE *f)
{
    static const char dir[] = "/VIDEO_TS/";
    size_t len = strlen(path);
    if (!css || strncmp(path, dir, sizeof dir - 1) || len < 4 || strcmp(path + len - 4, ".VOB"))
        return 0;
    const char *name = path + sizeof dir - 1; /* VTS_01_2.VOB */
    if (strlen(name) == 12 && !strncmp(name, "VTS_", 4) && name[7] >= '2' && name[7] <= '9') {
        char first[] = "/VIDEO_TS/VTS_nn_1.VOB";
        memcpy(first + 14, name + 4, 2);
        UDFFILE *t = udfread_file_open(udf, first);
        if (t) {
            uint32_t lba = udfread_file_lba(t, 0);
            udfread_file_close(t);
            if (lba)
                return lba;
        }
    }
    return udfread_file_lba(f, 0);
}

/* Whole blocks through libdvdcss, which decrypts the scrambled ones; runs of blocks that lie one
 * after another on the disc in one read. */
static int css_read(UDFFILE *f, uint32_t key, char *buf, size_t size, off_t off)
{
    int64_t end = udfread_file_size(f);
    if (off >= end)
        return 0;
    if ((int64_t)size > end - off)
        size = (size_t)(end - off);
    if ((int)key != css_key) {
        if (dvdcss_seek(css, (int)key, DVDCSS_SEEK_KEY) < 0)
            return -EIO;
        css_key = (int)key;
    }
    size_t got = 0;
    while (got < size) {
        uint32_t block = (uint32_t)((off + (off_t)got) / DVDCSS_BLOCK_SIZE);
        size_t skip = (size_t)((off + (off_t)got) % DVDCSS_BLOCK_SIZE);
        uint32_t want = (uint32_t)((skip + size - got + DVDCSS_BLOCK_SIZE - 1) / DVDCSS_BLOCK_SIZE);
        uint32_t lba = udfread_file_lba(f, block), n = 1;
        if (!lba)
            break;
        while (n < want && n < CSS_RUN && udfread_file_lba(f, block + n) == lba + n)
            n++;
        if (dvdcss_seek(css, (int)lba, DVDCSS_NOFLAGS) < 0)
            break;
        int r = dvdcss_read(css, css_buf, (int)n, DVDCSS_READ_DECRYPT);
        if (r <= 0)
            break;
        size_t len = (size_t)r * DVDCSS_BLOCK_SIZE - skip;
        if (len > size - got)
            len = size - got;
        memcpy(buf + got, css_buf + skip, len);
        got += len;
        if ((uint32_t)r < n)
            break;
    }
    return got ? (int)got : -EIO;
}

/* ---- file system ------------------------------------------------------------------------- */

struct open_file {
    UDFFILE *f;
    uint32_t key; /* css_key_block(): 0 for a plain file */
};

static void fill_dir(struct stat *st)
{
    st->st_mode = S_IFDIR | 0555;
    st->st_nlink = 2;
}

static void fill_file(struct stat *st, int64_t size)
{
    st->st_mode = S_IFREG | 0444;
    st->st_nlink = 1;
    st->st_size = size < 0 ? 0 : size;
    st->st_blksize = UDF_BLOCK_SIZE;
    st->st_blocks = (st->st_size + 511) / 512;
}

static int skip(const struct udfread_dirent *e)
{
    return e->d_type == UDF_DT_UNKNOWN || !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..");
}

/* A path's type comes from its parent's listing: opening it as a directory first would make
 * libudfread log an error for every file. */
static int u_getattr(const char *path, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_atime = st->st_mtime = st->st_ctime = mount_time;
    if (!strcmp(path, "/")) {
        fill_dir(st);
        return 0;
    }
    const char *slash = strrchr(path, '/');
    const char *name = slash + 1;
    char parent[PATH_MAX];
    size_t plen = (size_t)(slash - path);
    if (plen >= sizeof parent)
        return -ENAMETOOLONG;
    if (plen == 0)
        strcpy(parent, "/");
    else {
        memcpy(parent, path, plen);
        parent[plen] = 0;
    }

    int ret = -ENOENT;
    pthread_mutex_lock(&lock);
    UDFDIR *dir = udfread_opendir(udf, parent);
    if (dir) {
        struct udfread_dirent e;
        while (udfread_readdir(dir, &e)) {
            if (skip(&e) || strcmp(e.d_name, name))
                continue;
            if (e.d_type == UDF_DT_DIR) {
                fill_dir(st);
                ret = 0;
            } else {
                UDFFILE *f = udfread_file_openat(dir, name);
                if (f) {
                    fill_file(st, udfread_file_size(f));
                    udfread_file_close(f);
                    ret = 0;
                } else {
                    ret = -EIO;
                }
            }
            break;
        }
        udfread_closedir(dir);
    }
    pthread_mutex_unlock(&lock);
    return ret;
}

static int u_readdir(const char *path, void *buf, fuse_fill_dir_t fill, off_t off,
                     struct fuse_file_info *fi)
{
    (void)off;
    (void)fi;
    pthread_mutex_lock(&lock);
    UDFDIR *dir = udfread_opendir(udf, path);
    if (!dir) {
        pthread_mutex_unlock(&lock);
        return -ENOENT;
    }
    fill(buf, ".", NULL, 0);
    fill(buf, "..", NULL, 0);
    struct udfread_dirent e;
    while (udfread_readdir(dir, &e)) {
        if (skip(&e))
            continue;
        struct stat st = {0};
        st.st_mode = e.d_type == UDF_DT_DIR ? S_IFDIR : S_IFREG;
        if (fill(buf, e.d_name, &st, 0))
            break;
    }
    udfread_closedir(dir);
    pthread_mutex_unlock(&lock);
    return 0;
}

static int u_open(const char *path, struct fuse_file_info *fi)
{
    if ((fi->flags & O_ACCMODE) != O_RDONLY)
        return -EROFS;
    struct open_file *o = calloc(1, sizeof *o);
    if (!o)
        return -ENOMEM;
    pthread_mutex_lock(&lock);
    o->f = udfread_file_open(udf, path);
    if (o->f)
        o->key = css_key_block(path, o->f);
    pthread_mutex_unlock(&lock);
    if (!o->f) {
        free(o);
        return -ENOENT;
    }
    fi->fh = (uint64_t)(uintptr_t)o;
    fi->keep_cache = 1;
    return 0;
}

static int u_read(const char *path, char *buf, size_t size, off_t off, struct fuse_file_info *fi)
{
    (void)path;
    struct open_file *o = (struct open_file *)(uintptr_t)fi->fh;
    size_t got = 0;
    int ret = 0;
    pthread_mutex_lock(&lock);
    if (o->key) {
        ret = css_read(o->f, o->key, buf, size, off);
        pthread_mutex_unlock(&lock);
        return ret;
    }
    if (udfread_file_seek(o->f, off, UDF_SEEK_SET) < 0) {
        ret = -EIO;
    } else {
        while (got < size) {
            ssize_t r = udfread_file_read(o->f, buf + got, size - got);
            if (r < 0) {
                ret = -EIO;
                break;
            }
            if (r == 0)
                break;
            got += (size_t)r;
        }
    }
    pthread_mutex_unlock(&lock);
    /* Short read with data: return what came. Nothing and an error: the disc is gone or bad. */
    return got ? (int)got : ret;
}

static int u_release(const char *path, struct fuse_file_info *fi)
{
    (void)path;
    struct open_file *o = (struct open_file *)(uintptr_t)fi->fh;
    pthread_mutex_lock(&lock);
    udfread_file_close(o->f);
    pthread_mutex_unlock(&lock);
    free(o);
    return 0;
}

static int u_statfs(const char *path, struct statvfs *sv)
{
    (void)path;
    memset(sv, 0, sizeof *sv);
    sv->f_bsize = sv->f_frsize = UDF_BLOCK_SIZE;
    sv->f_blocks = disc_blocks;
    sv->f_namemax = 255;
    sv->f_flag = ST_RDONLY;
    return 0;
}

static const struct fuse_operations ops = {
    .getattr = u_getattr,
    .readdir = u_readdir,
    .open = u_open,
    .read = u_read,
    .release = u_release,
    .statfs = u_statfs,
};

/* ---- main -------------------------------------------------------------------------------- */

static int take_device(void *data, const char *arg, int key, struct fuse_args *out)
{
    (void)data;
    (void)out;
    if (key == FUSE_OPT_KEY_NONOPT && !device) {
        device = arg;
        return 0; /* ours: not passed on to FUSE */
    }
    return 1;
}

int udffs_main(int argc, char **argv)
{
    struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
    if (fuse_opt_parse(&args, NULL, NULL, take_device) < 0)
        return 1;
    if (!device) {
        fprintf(stderr, "usage: discfs udf <device|image> <mountpoint> [-f] [-o allow_other,...]\n");
        return 1;
    }

    udfread_block_input *in = dev_open(device);
    if (!in) {
        fprintf(stderr, "discfs udf: %s: %s\n", device, strerror(errno));
        return 1;
    }
    udf = udfread_init();
    if (!udf || udfread_open_input(udf, in) < 0) {
        fprintf(stderr, "discfs udf: %s: no UDF file system\n", device);
        return 2;
    }
    const char *vol = udfread_get_volume_id(udf);
    fprintf(stderr, "discfs udf: %s: volume \"%s\"\n", device, vol ? vol : "");
    css_open();
    mount_time = time(NULL);

    /* Ours first: options given on the command line (fsname) come later and win. */
    char opts[PATH_MAX + 128];
    snprintf(opts, sizeof opts,
             "-oro,fsname=%s,subtype=udf,attr_timeout=60,entry_timeout=60,negative_timeout=60",
             device);
    fuse_opt_insert_arg(&args, 1, opts);
    int ret = fuse_main(args.argc, args.argv, &ops, NULL);
    fuse_opt_free_args(&args);
    if (css)
        dvdcss_close(css);
    udfread_close(udf);
    return ret;
}
