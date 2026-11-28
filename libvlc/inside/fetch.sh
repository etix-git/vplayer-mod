#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Fetch the VLC source into third_party/ and apply our patches (libvlc/patches/vlc), once.
# Runs in the build container (needs only git): ROOT, VLC_SRC and VLC_VERSION come from the caller;
# VLC_REPO (optional) another copy of VLC's repository, e.g. https://github.com/videolan/vlc.git.
set -euo pipefail
: "${ROOT:?}" "${VLC_SRC:?}" "${VLC_VERSION:?}"

if [[ ! -d "$VLC_SRC" ]]; then
    git clone --depth 1 --branch "$VLC_VERSION" "${VLC_REPO:-https://code.videolan.org/videolan/vlc.git}" "$VLC_SRC.tmp"
    mv "$VLC_SRC.tmp" "$VLC_SRC"
fi

# Our changes to VLC live as patches in libvlc/patches/vlc, applied once to the checkout.
for p in "$ROOT"/libvlc/patches/vlc/*.patch; do
    [[ -e "$p" ]] || continue
    if git -C "$VLC_SRC" apply --check "$p" 2>/dev/null; then
        git -C "$VLC_SRC" apply "$p" && echo "applied $(basename "$p")"
    elif ! git -C "$VLC_SRC" apply --reverse --check "$p" 2>/dev/null; then
        echo "error: $(basename "$p") neither applies nor is already applied" >&2; exit 1
    fi
done
