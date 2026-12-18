# Corresponding source of a release

A Pylon `.ipk` from this repository (etix-git/vplayer-mod) is built from the parts below. Together they
are the package's complete corresponding source (GPL-3.0 §6). The package names this page in
`licenses/SOURCE.txt`.

| Part | Where | Pinned by |
|---|---|---|
| Pylon itself, build scripts, our VLC patches | this repository at the release tag, e.g. [`v1.5.0`](https://github.com/etix-git/vplayer-mod/tree/v1.5.0) (GitHub's "Source code" archive of the release) | the tag |
| webos-native-app-kit | our fork <https://github.com/etix-git/webos-native-app-kit>, from the original <https://github.com/Native-Webos/webos-native-app-kit> | commit `KIT_REF` in the `Makefile` (`10d4b7a907f24f18649e8c8cd8e36cc7bc71d7f7` in v1.5.0) |
| VLC 3.0.24 | <https://code.videolan.org/videolan/vlc>, also on <https://github.com/videolan/vlc> | tag `3.0.24`, commit `6de05adcbaf2e8b85fe86aad4169393098628119`; `libvlc/patches/vlc/` applied on top |
| VLC's contribs (FFmpeg, libass, dav1d, …) | VideoLAN's contrib mirror <https://downloads.videolan.org/pub/contrib/>, else each project's own site, as VLC's build fetches them | `contrib/src/*/SHA512SUMS` in VLC's source (postproc: the git commit in its `.githash`) |
| The CD/DVD programs' libraries and fuseiso (`dvd/` in the package) | built as contribs too, by our recipes in `libvlc/patches/vlc/0013-contrib-disc-tools.patch`: libudfread 1.1.2 (VideoLAN), libcdio 2.1.0 (GNU), libfuse 2.9.9 (GitHub releases; linked into `discfs` and `fuseiso`), fuseiso 20070708 with Debian's patches (Debian's `orig` and `debian` tarballs, deb.debian.org); `discfs` itself is `app/dvd/` in this repository | the `SHA512SUMS` in those recipes |
| The GNU C Library 2.12.2, linked into `dvd/bin/discfs` (the other programs use the TV's) | openlgtv's glibc 2.12.2 <https://github.com/openlgtv/glibc>, as the webOS NDK <https://github.com/openlgtv/buildroot-nc4> builds it (`package/glibc/glibc.mk`) | commit `cc0e3d68d499414502400a589007225f03b22437`, from the NDK release `NDK_VERSION` in `libvlc/Dockerfile` (`webos-b17b4cc`) |

## Getting all of it

```sh
git clone https://github.com/etix-git/vplayer-mod && cd vplayer-mod
git checkout v1.5.0
make full-sources    # third_party/: the kit at KIT_REF, VLC with our patches, every contrib tarball
make ipk             # builds the same package (Docker; the contribs take about an hour the first time)
```

`make full-sources` downloads and builds nothing else: it needs git, Docker and the network. The
contrib tarballs come from VideoLAN's mirror or the project's own site, as VLC's build fetches them,
and every file is checked against VLC's SHA512SUMS.

If one of the places above goes away:

- the kit: the original has the pinned commit too:
  `make full-sources KIT_REPO=https://github.com/Native-Webos/webos-native-app-kit.git`;
- VLC: `make full-sources VLC_REPO=https://github.com/videolan/vlc.git`;
- the contribs: `CONTRIB_MIRROR=<URL>` names a release or folder that has `tarballs.txt` and the
  files it lists, tried before VLC's own sites (`ls third_party/vlc-3.0.24/contrib/tarballs` after
  `make full-sources` gives both).

`make source-tarball TAG=vX.Y.Z` packs the repository at the tag and `third_party/` into one archive
(about 400 MB), for an offline copy.
