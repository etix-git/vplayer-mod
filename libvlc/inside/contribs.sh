#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build VLC's contribs (third-party libraries) for webOS, static and position-independent.
# FETCH_ONLY=1: only download their source tarballs into $VLC_SRC/contrib/tarballs (VideoLAN's mirror
# first, checked against contrib/src/*/SHA512SUMS) and stop: the release's corresponding source.
source "$(dirname "$0")/env.sh"

# Not built, and why:
#   GUI toolkits / desktop-only: qt qtsvg sdl SDL_image caca ncurses glew sparkle breakpad growl
#                                 xau xcb xcb-proto xorg-macros xproto wix wixlzx mingw64 d3d9 d3d11 amf vpl
#   encoders (transcoding to files is not a TV use case; revisit for the sout path): x262 x264 x265
#                                 lame twolame shout
#   visualisations / niche, heavy: goom projectM chromaprint sidplay2 fluid fluidlite kate tiger
#                                 daala bpg asdcplib openapv crystalhd jack mysofa
#   protobuf: only for the Chromecast renderer
#   aom: AV1 is decoded by dav1d in software, and by the TV in hardware
#   vpx: FFmpeg decodes VP8/VP9 in software, the TV decodes VP9 in hardware
#   fontconfig: libass runs without it; fonts come from the app's own fonts/ directory
DISABLE=(
    qt qtsvg sdl SDL_image caca ncurses glew sparkle breakpad growl
    xau xcb xcb-proto xorg-macros xproto wix wixlzx mingw64 d3d9 d3d11 amf vpl
    x262 x264 x265 lame twolame shout
    goom projectM chromaprint sidplay2 fluid fluidlite kate tiger
    daala bpg asdcplib openapv crystalhd jack mysofa
    protobuf aom fontconfig vpx
)

mkdir -p "$CONTRIB_BUILD"
cd "$CONTRIB_BUILD"
if [[ ! -f Makefile ]]; then
    args=(--host="$HOST" --prefix="$CONTRIB_PREFIX")
    for p in "${DISABLE[@]}"; do args+=("--disable-$p"); done
    "$VLC_SRC/contrib/bootstrap" "${args[@]}"
fi

echo "=== contribs to build ==="
make list
# CONTRIB_MIRROR: a release holding every tarball (named in its tarballs.txt), tried before VLC's own
# sites. VLC still checks each file against contrib/src/*/SHA512SUMS; what the mirror lacks it
# downloads as usual.
if [[ -n "${CONTRIB_MIRROR:-}" ]]; then
    t="$VLC_SRC/contrib/tarballs"
    mkdir -p "$t"
    if list="$(curl -fsSL --retry 3 "$CONTRIB_MIRROR/tarballs.txt")"; then
        while read -r f; do
            [[ -n "$f" && ! -e "$t/$f" ]] || continue
            if curl -fsSL --retry 3 -o "$t/$f.part" "$CONTRIB_MIRROR/$f"; then
                mv "$t/$f.part" "$t/$f" && echo "from the mirror: $f"
            else
                rm -f "$t/$f.part"
            fi
        done <<< "$list"
    else
        echo "contrib mirror $CONTRIB_MIRROR: no tarballs.txt, VLC's own sites only" >&2
    fi
fi
make -j"$JOBS" fetch
if [[ "${FETCH_ONLY:-}" == 1 ]]; then
    make .sum-smb2 .sum-udfread .sum-cdio .sum-fuse .sum-fuseiso    # built below, not in the default set
    echo "=== contrib tarballs: $VLC_SRC/contrib/tarballs ==="
    exit 0
fi
# Contrib builds are not all parallel-safe at the top level; each package builds with -j inside.
make -j"$JOBS" -k || make
# Not selected by default on Linux: SMB2/3 shares (VLC's smb2 module). libdsm (SMB1 and NetBIOS
# discovery) is left out: it does not build against glibc 2.12's headers (struct timespec defined
# twice), and SMB1 is off by default on current Windows and NAS systems.
make -j"$JOBS" .smb2
# Not VLC's: Pylon's disc tools (app/dvd/, scripts/usb-mount.sh) read CDs and DVDs through FUSE, as
# the TV's kernel has no iso9660 or udf. libudfread and libcdio are linked in statically, libfuse
# only to link against (the TV has its own), fuseiso is a program; recipes in libvlc/patches/vlc/0013.
make -j"$JOBS" .udfread .cdio .fuse .fuseiso
echo "=== contribs done: $CONTRIB_PREFIX ==="
