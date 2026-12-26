// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs: Pylon's CD/DVD programs in one, for scripts/usb-mount.sh (docs/USB-DRIVES.md). Linked fully
 * statically (glibc, libfuse, libudfread, libdvdcss, libcdio), it needs nothing of the TV's but the
 * kernel: FUSE (/dev/fuse) and the CD/DVD driver (/dev/sr0). So it runs on any webOS, with a 32-bit
 * userland or a 64-bit kernel that runs 32-bit programs.
 *
 *   discfs probe <dev>                          what is in the drive              cdprobe.c
 *   discfs unlock <dev>                         unlocks the tray                  cdprobe.c
 *   discfs udf <dev> <mountpoint> [FUSE opts]   a UDF disc, DVD-Video (CSS)       udffs.c
 *   discfs cdda <dev> <mountpoint> [FUSE opts]  an audio CD, a WAV per track      cddafs.c
 *
 * The static glibc warns at link time about dlopen (libfuse's external modules) and getpwuid
 * (libdvdcss's key cache, which udffs turns off): neither is ever called.
 */
#include "discfs.h"

#include <fuse_opt.h>
#include <stdio.h>
#include <string.h>

int discfs_take_device(void *data, const char *arg, int key, struct fuse_args *out)
{
    const char **device = data;
    (void)out;
    if (key == FUSE_OPT_KEY_NONOPT && !*device) {
        *device = arg;
        return 0; /* ours: not passed on to FUSE */
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "";
    if (!strcmp(cmd, "probe") || !strcmp(cmd, "unlock"))
        return cdprobe_main(argc - 1, argv + 1);
    if (!strcmp(cmd, "udf"))
        return udffs_main(argc - 1, argv + 1);
    if (!strcmp(cmd, "cdda"))
        return cddafs_main(argc - 1, argv + 1);
    fprintf(stderr, "usage: discfs probe|unlock <device>\n"
                    "       discfs udf|cdda <device> <mountpoint> [-f] [-o allow_other,fsname=...]\n");
    return 1;
}
