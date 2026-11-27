# SPDX-License-Identifier: GPL-3.0-or-later
# The whole VPlayer build environment: docker is the only thing the host needs (see ../Makefile).
#   - VLC 3.0.x cross-build (contribs + libvlc + plugins), libvlc/inside/*.sh
#   - the app: host build + tests, webOS build + ipk (app/build.sh with the kit)
#   - the webosbrew NDK, relocated to the path the kit looks for first after WEBOS_NDK
#   - Rust + the armv7 target for the kit's libdovi (Dolby Vision Profile 7)
#   - webosbrew's package checks (firmware symbol inventory, ipk-verify) and ares-cli-rs for the TV
FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential autoconf automake autopoint libtool libtool-bin gettext pkg-config \
        cmake meson ninja-build bison flex gperf nasm yasm ragel help2man texinfo \
        python3 python3-venv python3-setuptools git wget curl ca-certificates \
        xz-utils bzip2 lzip unzip zip file patch rsync \
        lua5.2 liblua5.2-dev \
        qemu-user-static patchelf \
        libsdl2-dev libgles-dev libegl-dev \
        openssh-client sshpass \
    && rm -rf /var/lib/apt/lists/*

# webosbrew NDK (openlgtv/buildroot-nc4). A buildroot SDK only works from the path its
# relocate-sdk.sh was run at, so it is relocated here once and never moved.
# webos-b17b4cc is the GCC 12.2 release the kit and docs/RESEARCH.md are based on; later releases
# (webos-36b9236 and up) moved to GCC 14 and name the archive …_sdk-buildroot-x86_64.tar.gz.
ARG NDK_VERSION=webos-b17b4cc
ARG NDK_ASSET=arm-webos-linux-gnueabi_sdk-buildroot.tar.gz
ENV WEBOS_NDK=/opt/arm-webos-linux-gnueabi_sdk-buildroot
RUN curl -fsSL "https://github.com/openlgtv/buildroot-nc4/releases/download/${NDK_VERSION}/${NDK_ASSET}" \
        | tar -xz -C /opt \
    && test -x "$WEBOS_NDK/relocate-sdk.sh" \
    && "$WEBOS_NDK/relocate-sdk.sh" \
    && test -x "$WEBOS_NDK/bin/arm-webos-linux-gnueabi-gcc"

# Rust for libdovi. The toolchain is read-only at run time; CARGO_HOME (crate cache) is set per run
# to a writable folder by the Makefile.
ENV RUSTUP_HOME=/opt/rustup PATH=/opt/cargo/bin:$PATH
RUN curl -fsSL https://sh.rustup.rs | CARGO_HOME=/opt/cargo sh -s -- -y --no-modify-path --profile minimal \
    && CARGO_HOME=/opt/cargo rustup target add armv7-unknown-linux-gnueabi \
    && chmod -R a+rX /opt/rustup /opt/cargo

# Package checks the kit runs on every ipk (tools/verify.sh, tools/fw-check.py).
ARG TOOLBOX_VERSION=v20261017-2d5a7b6
ARG TOOLBOX_DEB_VERSION=0.10.0-1
RUN cd /tmp && for p in fw-symbols ipk-verify gen-manifest; do \
        curl -fsSLO "https://github.com/webosbrew/dev-toolbox-cli/releases/download/${TOOLBOX_VERSION}/webosbrew-toolbox-${p}_${TOOLBOX_DEB_VERSION}_amd64.deb"; \
    done \
    && apt-get update && apt-get install -y --no-install-recommends /tmp/webosbrew-toolbox-*.deb \
    && rm -rf /tmp/*.deb /var/lib/apt/lists/*

# ares-cli-rs: what the kit's tools/install.sh and launch.sh call.
ARG ARES_VERSION=v0.7.0
RUN curl -fsSL "https://github.com/webosbrew/ares-cli-rs/releases/download/${ARES_VERSION}/ares-cli-rs-${ARES_VERSION}-linux-x86_64.tar.gz" \
        | tar -xz -C /tmp \
    && find /tmp -maxdepth 3 -type f -name 'ares-*' -perm -u+x -exec install -m 0755 {} /usr/local/bin/ \; \
    && rm -rf /tmp/* \
    && command -v ares-install ares-launch ares-setup-device

# Containers run as the host user. The repo is bind-mounted, so git must trust it whoever owns it.
RUN git config --system --add safe.directory '*'
# Home for ares (devices, keys): the Makefile mounts a named volume here, writable by any user.
RUN mkdir -m 1777 /home/vplayer

# Pillow for app/tools/*-shots.sh (BMP screenshots to PNG). A layer of its own: changing the first
# apt layer would rebuild everything after it (NDK, Rust).
RUN apt-get update && apt-get install -y --no-install-recommends python3-pil \
    && rm -rf /var/lib/apt/lists/*

# Contrib and configure scripts write caches under $HOME.
ENV HOME=/tmp
