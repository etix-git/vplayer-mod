dvd/bin/ holds the programs scripts/usb-mount.sh mounts CDs and DVDs with (docs/USB-DRIVES.md in
Pylon's source). The TV's kernel reads no CD or DVD file system, so they read the disc themselves
and serve it through the kernel's FUSE (/dev/fuse).

bin/discfs    probe, unlock: what is in the drive; udf: UDF discs (data DVDs, DVD-Video, CSS
              decrypted); cdda: audio CDs, a WAV file per track.
              Pylon's, GPL-3.0-or-later. Linked fully statically, so it needs no library of the
              TV's: libudfread 1.1.2 (LGPL-2.1-or-later), libdvdcss 1.4.3 (GPL-2.0-or-later),
              libcdio 2.1.0 (GPL-3.0-or-later), libfuse 2.9.9 (LGPL-2.1) and the GNU C Library
              2.12.2 (LGPL-2.1-or-later) are built in.
bin/fuseiso   ISO 9660 discs (Joliet, Rock Ridge).
              fuseiso 20070708 by Dmitry Morozhnikov, GPL-2.0-or-later, with Debian's patches
              (fuseiso 20070708-7); libfuse 2.9.9 (LGPL-2.1) built in, glib and the C library
              are the TV's.

Licence texts: the GPL 3 in licenses/LICENSE, the GPL 2 and the LGPL 2.1 in vlc-licenses/.

Where to get the source: licenses/SOURCE.txt. Pylon's own program is in app/dvd/ there; the
libraries' and fuseiso's source tarballs are in third_party/vlc-3.0.24/contrib/tarballs/, built by
the recipes in libvlc/patches/vlc/0013-contrib-disc-tools.patch; the GNU C Library is the webOS
NDK's (docs/SOURCES.md).
