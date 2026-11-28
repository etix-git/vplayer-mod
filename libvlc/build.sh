#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-build libvlc 3.0.x for LG webOS (armv7, softfp, glibc 2.12) inside Docker.
# Usually driven by the top-level Makefile (make libvlc); this script works on its own too.
#
#   libvlc/build.sh image        build the Docker image (once; the NDK is inside it)
#   libvlc/build.sh fetch        clone VLC into third_party/ and apply libvlc/patches/vlc
#   libvlc/build.sh tarballs     fetch + download the contribs' source tarballs only (no build)
#   libvlc/build.sh contribs     fetch + build VLC's third-party libraries (static, -fPIC)
#   libvlc/build.sh vlc          configure + build libvlc, libvlccore and the plugins (then modules)
#   libvlc/build.sh modules      our own VLC modules (../modules) into the runtime
#   libvlc/build.sh all          image + contribs + vlc
#   libvlc/build.sh shell        a shell in the build container
#
# Output: build/libvlc/stage/  (lib/libvlc.so*, lib/libvlccore.so*, lib/vlc/plugins/**, include/vlc)
# Logs:   build/libvlc/logs/
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VLC_VERSION="${VLC_VERSION:-3.0.24}"
IMAGE="${IMAGE:-vplayer-build:2}"
VLC_SRC="$ROOT/third_party/vlc-$VLC_VERSION"
mkdir -p "$ROOT/build/libvlc/logs"

# The NDK is baked into the image (libvlc/Dockerfile). WEBOS_NDK=… uses a host copy instead,
# bind-mounted at its own path (a buildroot SDK only works where relocate-sdk.sh put it).
NDK_MOUNT=() NDK=/opt/arm-webos-linux-gnueabi_sdk-buildroot
if [[ -n "${WEBOS_NDK:-}" ]]; then
    [[ -x "$WEBOS_NDK/bin/arm-webos-linux-gnueabi-gcc" ]] || { echo "error: webOS NDK not found at $WEBOS_NDK" >&2; exit 1; }
    NDK="$(cd "$WEBOS_NDK" && pwd -P)"
    NDK_MOUNT=(-v "$NDK:$NDK:ro")
fi

# build/ may be a symlink to a Linux folder (sources on a Windows drive under WSL: slow, and
# stamped with the Windows clock, which meson rejects as skew). Mount its target at its own path
# so the link resolves in the container too.
BUILD_MOUNT=()
if [[ -L "$ROOT/build" ]]; then
    BUILD_REAL="$(readlink -f "$ROOT/build")"
    BUILD_MOUNT=(-v "$BUILD_REAL:$BUILD_REAL")
fi

run() {
    # DOCKER_ARGS: extra docker run options.
    docker run --rm ${DOCKER_TTY:-} ${DOCKER_ARGS:-} \
        --user "$(id -u):$(id -g)" \
        -v "$ROOT:$ROOT" "${BUILD_MOUNT[@]}" "${NDK_MOUNT[@]}" \
        -e NDK="$NDK" -e ROOT="$ROOT" -e VLC_SRC="$VLC_SRC" -e VLC_VERSION="$VLC_VERSION" \
        -e JOBS="${JOBS:-$(nproc)}" -e VLC_REPO="${VLC_REPO:-}" -e CONTRIB_MIRROR="${CONTRIB_MIRROR:-}" \
        -w "$ROOT" "$IMAGE" "$@"
}

case "${1:-all}" in
    image)    docker build -t "$IMAGE" "$ROOT/libvlc" ;;
    fetch)    run bash libvlc/inside/fetch.sh ;;
    tarballs) "$0" fetch && run env FETCH_ONLY=1 bash libvlc/inside/contribs.sh ;;
    contribs) "$0" fetch && run bash libvlc/inside/contribs.sh 2>&1 | tee "$ROOT/build/libvlc/logs/contribs.log" ;;
    vlc)      "$0" fetch && run bash libvlc/inside/vlc.sh 2>&1 | tee "$ROOT/build/libvlc/logs/vlc.log" && "$0" modules ;;
    modules)  run bash libvlc/inside/modules.sh 2>&1 | tee "$ROOT/build/libvlc/logs/modules.log" ;;
    all)      "$0" image && "$0" contribs && "$0" vlc ;;
    shell)    DOCKER_TTY=-it run bash ;;
    *)        echo "usage: $0 [image|fetch|tarballs|contribs|vlc|modules|all|shell]" >&2; exit 2 ;;
esac
