# SPDX-License-Identifier: GPL-3.0-or-later
# Pylon (VPlayer): build, test, package and install. Everything runs in Docker: docker (and make)
# is all the host needs. The image (libvlc/Dockerfile) carries the webosbrew NDK, cmake, Rust,
# webosbrew's package checks and ares-cli-rs.
#
#   make help                 the targets
#   make test                 host build + unit and e2e tests (no libVLC on the host)
#   make shots                screenshots of the main screens, no TV needed → build/shots/*.png
#   make ipk                  libVLC (first time: ~1 h of contribs) + the app → dist/*.ipk
#   make tv-add TV=10.0.0.5   register a Developer Mode TV, then: make tv-key
#   make tv-add TV=10.0.0.5 TV_USER=root   or a rooted one (SSH on 22, asks for root's password)
#   make deploy               ipk + install + launch
#
# Where things are:
#   third_party/      the kit and VLC sources (host folder: browse and edit them)
#   dist/             the packages (host folder)
#   build/            libVLC, logs (build/libvlc/logs), make's stamps. With the sources on a
#                     Windows drive under WSL, make it a symlink to a Linux folder
#                     (ln -s ~/lab/tv/vplayer/build build): /mnt/* is slow and stamps files with
#                     the Windows clock, which meson rejects as clock skew. The link's target is
#                     mounted into the containers at its own path.
#   Docker volumes    vplayer-app-build (app/build/: CMake builds), vplayer-home (registered TVs).
#
# Variables: KIT=/abs/path (a local kit checkout instead of third_party/), KIT_REF, JOBS,
#            ARES_DEVICE (which registered TV), WEBOS_NDK=/abs/path (a host NDK, libVLC only).

SHELL := bash
.SHELLFLAGS := -eo pipefail -c
.DEFAULT_GOAL := help
.DELETE_ON_ERROR:
.NOTPARALLEL:

ROOT        := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
IMAGE       := vplayer-build:2
APP_ID      := com.sostk.vplayer
JOBS        ?= $(shell nproc)
UID_GID     := $(shell id -u):$(shell id -g)
TTY         := $(shell [ -t 0 ] && echo -it)

# The webOS native app kit, pinned. KIT=/abs/path mounts a local checkout instead. Our fork keeps the
# pinned commit; the original is https://github.com/Native-Webos/webos-native-app-kit.git.
KIT_REPO    ?= https://github.com/etix-git/webos-native-app-kit.git
KIT_REF     ?= c99eafc64fba34e4bf7640a422edf10542fbd4ed
VLC_VERSION ?= 3.0.24
# Where VLC comes from (github.com/videolan/vlc.git is VideoLAN's own copy). The contribs' tarballs
# come from VideoLAN's mirror or each project's site, as VLC's build fetches them; CONTRIB_MIRROR=<URL>
# names a folder with tarballs.txt and the files it lists, tried first (docs/SOURCES.md).
VLC_REPO    ?= https://code.videolan.org/videolan/vlc.git
CONTRIB_MIRROR ?=
ifdef KIT
  KIT_DIR   := $(abspath $(KIT))
  KIT_MOUNT := -v $(KIT_DIR):$(KIT_DIR)
  KIT_STAMP :=
else
  KIT_DIR   := $(ROOT)/third_party/webos-native-app-kit
  KIT_MOUNT :=
  KIT_STAMP := build/.stamps/kit-$(KIT_REF)
endif

STAMPS   := build/.stamps
IMG      := $(STAMPS)/image
VOL_APP_BUILD := vplayer-app-build
VOL_HOME      := vplayer-home
# build/ as a symlink: its target, mounted at its own path so the link resolves in the containers.
BUILD_REAL := $(if $(shell test -L $(ROOT)/build && test -d $(ROOT)/build && echo y),$(realpath $(ROOT)/build))
VOLUMES  := $(if $(BUILD_REAL),-v $(BUILD_REAL):$(BUILD_REAL)) -v $(VOL_APP_BUILD):$(ROOT)/app/build
# In build/: libvlc/build.sh's steps finished (it has no marker of its own). -2: the disc tools'
# contribs (0.1.5) were added, -3: libfuse static; contribs.sh skips what is already built.
CONTRIBS_DONE := build/libvlc/.contribs-done-3
RUNTIME_DONE  := build/libvlc/.runtime-done
DIST_IN  := app/build/webos-release/dist
DIST     := dist

# A command in the build container, as the host user, with the repo at the same path, build/'s
# target and the app/build/ volume. CARGO_HOME: the kit's libdovi crate cache. ARES_DEVICE only when
# set: ares-install and ares-launch take an empty one as a device named "" ("Device not found").
IN = docker run --rm $(VOLUMES) --user $(UID_GID) -v $(ROOT):$(ROOT) -w $(ROOT) $(IMAGE)
RUN = docker run --rm $(TTY) $(EXTRA) --user $(UID_GID) \
	-v $(ROOT):$(ROOT) $(VOLUMES) -w $(ROOT) $(KIT_MOUNT) \
	-e WNK_KIT_DIR=$(KIT_DIR) -e JOBS=$(JOBS) -e CARGO_HOME=$(ROOT)/build/.cache/cargo \
	$(if $(ARES_DEVICE),-e ARES_DEVICE=$(ARES_DEVICE)) -e HOME=$(HOME_IN) \
	$(HOME_MOUNT) $(IMAGE)
HOME_IN    := /tmp
HOME_MOUNT :=
# ares-cli-rs keeps devices and keys under $HOME: a named volume, so they survive the container.
# private: not passed on to prerequisites (install → ipk builds with the usual HOME).
TV_TARGETS := install launch close tv-add tv-default tv-key tv-list tv-remove
$(TV_TARGETS): private HOME_IN := /home/vplayer
$(TV_TARGETS): private HOME_MOUNT := -v $(VOL_HOME):/home/vplayer

# libvlc/build.sh runs its own containers (and mounts build/'s target itself).
LIBVLC = IMAGE=$(IMAGE) JOBS=$(JOBS) VLC_VERSION=$(VLC_VERSION) VLC_REPO=$(VLC_REPO) \
	CONTRIB_MIRROR=$(CONTRIB_MIRROR) libvlc/build.sh

# The repository whose releases the manifest points at (app/tools/make-manifest.py).
REPO        ?= https://github.com/etix-git/vplayer-mod

ipk_latest = $(shell ls -t $(DIST)/$(APP_ID)_*_arm.ipk 2>/dev/null | head -n 1)

.PHONY: help image volumes kit sources full-sources test host asan run shots libvlc contribs libvlc-rebuild modules \
	ipk webos install launch close deploy tv-add tv-default tv-key tv-list tv-remove manifest source-tarball shell doctor \
	clean distclean purge

help: ## this list
	@grep -hE '^[a-z][a-zA-Z0-9_-]*:.*## ' $(MAKEFILE_LIST) | \
		awk -F':.*## ' '{ printf "  \033[1m%-16s\033[0m %s\n", $$1, $$2 }'

# --- environment -------------------------------------------------------------------------------

image: $(IMG) ## build the Docker image (NDK, cmake, Rust, ares-cli-rs; once)
$(IMG): libvlc/Dockerfile
	docker build -t $(IMAGE) libvlc
	@mkdir -p $(@D) && touch $@

# A new volume belongs to root: hand it to the host user (cheap, so on every run).
volumes: | $(IMG)
	@docker run --rm -v $(VOL_APP_BUILD):/v $(IMAGE) chown $(UID_GID) /v

kit: $(KIT_STAMP) ## fetch the kit at KIT_REF into third_party/
build/.stamps/kit-%: | $(IMG)
	$(RUN) bash -c 'set -e; d=$(KIT_DIR); \
		[ -d "$$d/.git" ] || git clone --filter=blob:none --no-checkout $(KIT_REPO) "$$d"; \
		git -C "$$d" remote set-url origin $(KIT_REPO); \
		git -C "$$d" cat-file -e "$*^{commit}" 2>/dev/null || git -C "$$d" fetch origin; \
		git -C "$$d" checkout --detach "$*"'
	@rm -f $(STAMPS)/kit-* && touch $@

sources: kit | $(IMG) ## fetch the kit and VLC (with our patches) into third_party/
	$(LIBVLC) fetch

full-sources: sources ## also the contribs' source tarballs: the whole corresponding source, no build
	$(LIBVLC) tarballs

doctor: kit volumes ## what the build image has (the kit's tools/doctor.sh)
	$(RUN) $(KIT_DIR)/tools/doctor.sh

shell: kit volumes ## a shell in the build container
	$(RUN) bash

# --- the app on the desktop ---------------------------------------------------------------------

test: host ## host build + tests (same as host)
host: kit volumes ## host debug build + ctest
	$(RUN) app/build.sh host

asan: kit volumes ## the same with AddressSanitizer + UBSan
	$(RUN) app/build.sh asan

# On WSL2 the window goes through WSLg; on a Linux desktop through the X socket.
run: private EXTRA = -e DISPLAY -e WAYLAND_DISPLAY -e XDG_RUNTIME_DIR -e PULSE_SERVER \
	-v /tmp/.X11-unix:/tmp/.X11-unix $(if $(wildcard /mnt/wslg),-v /mnt/wslg:/mnt/wslg) \
	$(if $(XDG_RUNTIME_DIR),-v $(XDG_RUNTIME_DIR):$(XDG_RUNTIME_DIR))
run: kit volumes ## run the app on the desktop (arrows, Enter, Escape)
	$(RUN) app/build.sh run

# Offscreen host runs with scripted keys (app/tools/host-shots.sh, player-shots.sh). SAMPLE: a folder
# shown as an extra drive; VIDEO: a video in a folder with others, adds the player's panel tabs. They
# may sit outside the repo: mounted read-only at their own paths.
OUT ?= build/shots
shots: private EXTRA = \
	$(if $(SAMPLE),-e SHOTS_SAMPLE=$(abspath $(SAMPLE)) -v $(abspath $(SAMPLE)):$(abspath $(SAMPLE)):ro) \
	$(if $(VIDEO),-e SHOTS_VIDEO=$(abspath $(VIDEO)) -v $(abspath $(dir $(VIDEO))):$(abspath $(dir $(VIDEO))):ro)
shots: kit volumes ## screenshots of the main screens: [OUT=build/shots] [SAMPLE=folder] [VIDEO=file]
	$(RUN) app/build.sh shots $(abspath $(OUT))

# --- libVLC (libvlc/build.sh) -------------------------------------------------------------------
# Each step is skipped once its marker is in build/libvlc; *-rebuild and modules force them.

contribs: volumes ## VLC's third-party libraries (~1 h the first time)
	@if $(IN) test -e $(CONTRIBS_DONE); then echo "contribs: built"; else \
		$(LIBVLC) contribs && $(IN) touch $(CONTRIBS_DONE); fi

libvlc: contribs ## libvlc + plugins + our modules → build/libvlc/runtime
	@if $(IN) test -e $(RUNTIME_DONE); then echo "libvlc: built"; else \
		$(LIBVLC) vlc && $(IN) touch $(RUNTIME_DONE); fi

libvlc-rebuild: contribs ## rebuild libvlc + modules (after a patch or a modules/ change)
	$(IN) rm -f $(RUNTIME_DONE)
	$(LIBVLC) vlc
	$(IN) touch $(RUNTIME_DONE)

modules: libvlc ## rebuild only our VLC modules (modules/) into the runtime
	$(LIBVLC) modules

# --- the TV -------------------------------------------------------------------------------------

webos: ipk
ipk: kit libvlc ## webOS build + package check → dist/*.ipk
	$(RUN) bash -c 'app/build.sh webos && mkdir -p $(DIST) && cp -p $(DIST_IN)/*.ipk $(DIST)/'
	@ls -l $(DIST)

install: ipk ## install the newest ipk on the TV (ARES_DEVICE, else the default device)
	$(RUN) app/build.sh install

launch: kit volumes ## start the app on the TV
	$(RUN) app/build.sh launch

close: kit volumes ## close the app on the TV
	$(RUN) $(KIT_DIR)/tools/launch.sh --close $(APP_ID)

deploy: install launch ## ipk + install + launch

# A Developer Mode TV: prisoner on port 9922, then make tv-key fetches its key. A rooted TV:
# TV_USER=root, SSH on port 22 (TV_PORT), and tv-add asks for the password, which ares keeps in the
# vplayer-home volume. The device is "tv" unless TV_NAME says otherwise (tools/tv-keys.sh expects "tv").
# TV_NAME, not NAME: shells often export NAME (the host name). The first TV added is the default one
# (install and launch without ARES_DEVICE); a later one does not take it: make tv-default TV_NAME= does.
# (ares-setup-device --add with "default":true leaves the other devices' flag, and two defaults result.)
TV_USER ?= prisoner
TV_PORT ?= $(if $(filter root,$(TV_USER)),22,9922)

tv-add: | $(IMG) ## register a TV: TV=<ip> [TV_NAME=tv] [TV_USER=root: rooted, SSH on 22, asks for the password]
	@[ -n "$(TV)" ] || { echo "usage: make tv-add TV=<ip> [TV_NAME=tv] [TV_USER=root [TV_PORT=22]]" >&2; exit 2; }
	$(RUN) bash -c 'ares-setup-device --add "$(or $(TV_NAME),tv)" -i '"'"'{"host":"$(TV)","port":$(TV_PORT),"username":"$(TV_USER)"}'"'"' && \
		{ ares-setup-device --list | grep -qF "(default)" || ares-setup-device --default "$(or $(TV_NAME),tv)"; }'
ifneq ($(TV_USER),prisoner)
	@# The password goes in as JSON made by Python (any quote or backslash in it stays intact), and
	@# never on a command line make echoes.
	$(RUN) bash -c 'read -rsp "password for $(TV_USER)@$(TV): " pw && echo && \
		ares-setup-device --modify "$(or $(TV_NAME),tv)" \
			-i "$$(python3 -c "import json, sys; print(json.dumps({\"password\": sys.argv[1]}))" "$$pw")" >/dev/null && \
		echo "password stored for $(or $(TV_NAME),tv)"'
endif

tv-default: | $(IMG) ## the TV install and launch use without ARES_DEVICE: TV_NAME=<name>
	@[ -n "$(TV_NAME)" ] || { echo "usage: make tv-default TV_NAME=<name>" >&2; exit 2; }
	$(RUN) ares-setup-device --default $(TV_NAME)

tv-key: | $(IMG) ## fetch a Developer Mode TV's key (passphrase from the Developer Mode app) [TV_NAME=]
	$(RUN) ares-novacom $(if $(or $(ARES_DEVICE),$(TV_NAME)),-d $(or $(ARES_DEVICE),$(TV_NAME))) --getkey

tv-list: | $(IMG) ## registered TVs
	$(RUN) ares-setup-device --list

tv-remove: | $(IMG) ## forget a TV: TV_NAME=<name>
	@[ -n "$(TV_NAME)" ] || { echo "usage: make tv-remove TV_NAME=<name>" >&2; exit 2; }
	$(RUN) ares-setup-device --remove $(TV_NAME)

manifest: | $(IMG) ## Homebrew Channel manifest for the newest ipk in dist/: TAG=vX.Y.Z
	@[ -n "$(TAG)" ] || { echo "usage: make manifest TAG=vX.Y.Z" >&2; exit 2; }
	@[ -n "$(ipk_latest)" ] || { echo "no package yet: make ipk" >&2; exit 1; }
	$(RUN) python3 app/tools/make-manifest.py $(ipk_latest) $(TAG) $(DIST)/$(APP_ID).manifest.json
	@echo $(DIST)/$(APP_ID).manifest.json
manifest: private EXTRA = -e REPO=$(REPO)

# An offline copy of a release's corresponding source (docs/SOURCES.md says where it is otherwise):
# the repo at TAG plus third_party/ as make full-sources leaves it. Optional, ~400 MB.
source-tarball: full-sources ## offline source archive → dist/Pylon-<TAG>-source.tar.gz: TAG=vX.Y.Z
	@[ -n "$(TAG)" ] || { echo "usage: make source-tarball TAG=vX.Y.Z" >&2; exit 2; }
	@[ -d third_party/webos-native-app-kit ] && [ -d third_party/vlc-$(VLC_VERSION) ] || \
		{ echo "third_party/ is not fetched: make sources" >&2; exit 1; }
	@mkdir -p $(DIST)
	git archive --format=tar --prefix=Pylon-$(TAG)/ $(TAG) > $(DIST)/.src.tar
	tar -rf $(DIST)/.src.tar --exclude=.git --exclude=autom4te.cache \
		--transform='s,^,Pylon-$(TAG)/,' third_party/webos-native-app-kit third_party/vlc-$(VLC_VERSION)
	gzip -f $(DIST)/.src.tar && mv $(DIST)/.src.tar.gz $(DIST)/Pylon-$(TAG)-source.tar.gz
	@echo $(DIST)/Pylon-$(TAG)-source.tar.gz

# --- cleaning -----------------------------------------------------------------------------------

clean: ## remove the app builds (the vplayer-app-build volume)
	-docker volume rm $(VOL_APP_BUILD)

distclean: clean ## also build/ (libVLC: the contribs take ~1 h to rebuild) and dist/
	@# build/ may be a symlink: empty its target, keep the link.
	[ ! -e build/ ] || find build/ -mindepth 1 -maxdepth 1 -exec rm -rf {} +
	rm -rf dist

purge: distclean ## also third_party/, the image and the vplayer-home volume (registered TVs)
	rm -rf third_party
	-docker image rm $(IMAGE)
	-docker volume rm $(VOL_HOME)
