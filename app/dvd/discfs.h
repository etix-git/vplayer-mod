// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs's commands, one per source file; argv[0] is the command ("probe", "udf", ...). */
#pragma once

int cdprobe_main(int argc, char **argv); /* probe, unlock: cdprobe.c */
int udffs_main(int argc, char **argv);   /* udf: udffs.c */
int cddafs_main(int argc, char **argv);  /* cdda: cddafs.c */

struct fuse_args;
/* fuse_opt_parse's callback for udf and cdda: the first argument that is not an option is the device,
 * put in `data` (a const char **) and kept from FUSE. discfs.c */
int discfs_take_device(void *data, const char *arg, int key, struct fuse_args *out);
