# Corresponding source of a release

A Pylon `.ipk` from this repository (Native-Webos/vplayer) is built from the parts below. Together they
are the package's complete corresponding source (GPL-3.0 §6). The package names this page in
`licenses/SOURCE.txt`.

| Part | Where | Pinned by |
|---|---|---|
| Pylon itself, build scripts, our VLC patches | this repository at the release tag, e.g. [`v0.2.1`](https://github.com/etix-git/vplayer-mod/tree/v0.2.1) (GitHub's "Source code" archive of the release) | the tag |
| webos-native-app-kit | our fork <https://github.com/etix-git/webos-native-app-kit>, from the original <https://github.com/Native-Webos/webos-native-app-kit> | commit `KIT_REF` in the `Makefile` (`c99eafc64fba34e4bf7640a422edf10542fbd4ed` at the time of writing) |
| SDL for webOS | our fork <https://github.com/etix-git/SDL-webOS> (branch `pylon`: window type and input region for picture in picture), from <https://github.com/webosbrew/SDL-webOS> | commit `WNK_SDL_WEBOS_TAG` in `app/CMakePresets.json` (`3522dec643e5500727f469732a127ae2895b53ba`); the kit applies its own patches on top |
| VLC 3.0.24 | <https://code.videolan.org/videolan/vlc>, also on <https://github.com/videolan/vlc> | tag `3.0.24`, commit `6de05adcbaf2e8b85fe86aad4169393098628119`; `libvlc/patches/vlc/` applied on top |
| VLC's contribs (FFmpeg, libass, dav1d, …) | VideoLAN's contrib mirror <https://downloads.videolan.org/pub/contrib/>, else each project's own site, as VLC's build fetches them | `contrib/src/*/SHA512SUMS` in VLC's source (postproc: the git commit in its `.githash`) |
| The CD/DVD programs' libraries and fuseiso (`dvd/` in the package) | built as contribs too, by our recipes in `libvlc/patches/vlc/0020-contrib-disc-tools.patch`: libudfread 1.1.2 (VideoLAN), libcdio 2.1.0 (GNU), libfuse 2.9.9 (GitHub releases; linked into `discfs` and `fuseiso`), fuseiso 20070708 with Debian's patches (Debian's `orig` and `debian` tarballs, deb.debian.org); `discfs` itself is `app/dvd/` in this repository | the `SHA512SUMS` in those recipes |
| The GNU C Library 2.12.2, linked into `dvd/bin/discfs` (the other programs use the TV's) | openlgtv's glibc 2.12.2 <https://github.com/openlgtv/glibc>, as the webOS NDK <https://github.com/openlgtv/buildroot-nc4> builds it (`package/glibc/glibc.mk`) | commit `cc0e3d68d499414502400a589007225f03b22437`, from the NDK release `NDK_VERSION` in `libvlc/Dockerfile` (`webos-b17b4cc`) |

## Getting all of it

```sh
git clone https://github.com/etix-git/vplayer-mod && cd vplayer-mod
git checkout vX.Y.Z
make full-sources    # third_party/: the kit at KIT_REF, VLC with our patches, every contrib tarball
make ipk             # builds the same package (Docker; the contribs take about an hour the first time)
```

`make full-sources` downloads and builds nothing else: it needs git, Docker and the network. The
contrib tarballs come from VideoLAN's mirror or the project's own site, as VLC's build fetches them,
and every file is checked against VLC's SHA512SUMS.

If one of the places above goes away:

- the kit: any copy that keeps the pinned commit, e.g. a GitHub fork:
  `make full-sources KIT_REPO=<another copy>`;
- VLC: `make full-sources VLC_REPO=https://github.com/videolan/vlc.git`;
- the contribs: `CONTRIB_MIRROR=<URL>` names a release or folder that has `tarballs.txt` and the
  files it lists, tried before VLC's own sites (`ls third_party/vlc-3.0.24/contrib/tarballs` after
  `make full-sources` gives both).

`make source-tarball TAG=vX.Y.Z` packs the repository at the tag and `third_party/` into one archive
(about 400 MB), for an offline copy.

## Interface fonts

Settings → Font offers Pylon Default (Inter, the font Pylon always had: `Inter-SemiBold.ttf` for the text,
`Inter-ExtraBold.ttf` for the bold, OFL 1.1, notice in `app/assets/fonts/OFL.txt`), the Ubuntu font
family and Roboto Condensed. Each has the letters of every language Pylon speaks.

Ubuntu's files are in `app/assets/fonts/` as Canonical published them in
<https://assets.ubuntu.com/v1/0cef8205-ubuntu-font-family-0.83.zip> (version 0.83, SHA-256
`61a2b342526fd552f19fef438bb9211a8212de19ad96e32a1209c039f1d68ecf`), unchanged and under their own names,
under the Ubuntu Font Licence 1.0 (`app/assets/fonts/UFL.txt`: the archive's `copyright.txt`, then its
`LICENCE.txt`). They are separate works shipped next to the program, not part of it.

| File | Face | SHA-256 |
|---|---|---|
| `Ubuntu-M.ttf` | Ubuntu Medium: the text | `e801a0867295367000c6dd3c337622ae4aaff85786ddbfbdb985ce774fe3cd62` |
| `Ubuntu-B.ttf` | Ubuntu Bold: the bold | `c90e629e932f768909bdce1481ccd259d8aff1490a4bc1cf94d5413492317336` |
| `Ubuntu-C.ttf` | Ubuntu Condensed (one weight: text and bold) | `6c1f68d2e85832feae9ea30d2a6c0ea71ea623e8ea342bf00a414f6493ccf720` |

Roboto Condensed is version 2.001 as Google Fonts first published it: <https://github.com/google/fonts>,
`apache/robotocondensed/` at `90abd17b4f97671435798b6147b698aa9087612f`, unchanged, under the Apache
License 2.0 (`app/assets/fonts/Apache-2.0.txt`, notice in `OFL.txt`):

| File | Face | SHA-256 |
|---|---|---|
| `RobotoCondensed-Regular.ttf` | Regular: the text | `d5cbe10cfb954e6d580525bd05536b21447ce29ab8a84e21da8a58b588190326` |
| `RobotoCondensed-Bold.ttf` | Bold: the bold | `0312269650316e083b0c6d006daef09fbb56b6d172e5c65c31e23f1c25dcd28c` |

Ubuntu's other faces (Light, Regular, Thin, italics, Mono) and Roboto Condensed's Light and italics are
left out: Pylon would never pick them (the text takes the face nearest SemiBold that leaves a heavier one
for the bold; italics are not offered). Static faces only: the kit's font code draws a variable font in
its default instance alone.
