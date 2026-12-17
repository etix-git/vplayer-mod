dvd/bin/ holds the programs scripts/usb-mount.sh mounts CDs and DVDs with (docs/USB-DRIVES.md in
Pylon's source). The TV's kernel reads no CD or DVD file system, so they read the disc themselves
and serve it through the TV's own FUSE (libfuse 2.9, /usr/lib/libfuse.so.2, not in this package).

bin/cdprobe   what is in the drive                 Pylon, GPL-3.0-or-later
bin/udffs     UDF: data DVDs, DVD-Video            Pylon, GPL-3.0-or-later, with libudfread 1.1.2
                                                   (LGPL-2.1-or-later) and libdvdcss 1.4.3
                                                   (GPL-2.0-or-later) built in
bin/cddafs    audio CDs, a WAV file per track      Pylon, GPL-3.0-or-later, with libcdio 2.1.0
                                                   (GPL-3.0-or-later) built in
bin/fuseiso   ISO 9660 (Joliet, Rock Ridge)        fuseiso 20070708 by Dmitry Morozhnikov,
                                                   GPL-2.0-or-later, with Debian's patches
                                                   (fuseiso 20070708-7)

Licence texts: the GPL 3 in licenses/LICENSE, the GPL 2 and the LGPL 2.1 in vlc-licenses/.

Where to get the source: licenses/SOURCE.txt. Pylon's own programs are in app/dvd/ there; the
others' source tarballs are in third_party/vlc-3.0.24/contrib/tarballs/, built by the recipes in
libvlc/patches/vlc/0013-contrib-disc-tools.patch.
