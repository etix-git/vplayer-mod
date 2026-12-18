// SPDX-License-Identifier: GPL-3.0-or-later
/* discfs's commands, one per source file; argv[0] is the command ("probe", "udf", ...). */
#pragma once

int cdprobe_main(int argc, char **argv); /* probe, unlock: cdprobe.c */
int udffs_main(int argc, char **argv);   /* udf: udffs.c */
int cddafs_main(int argc, char **argv);  /* cdda: cddafs.c */
