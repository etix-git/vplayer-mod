# Corresponding source of a release

A Pylon `.ipk` from this repository (etix-git/vplayer-mod) is built from the parts below. Together they
are the package's complete corresponding source (GPL-3.0 §6). The package names this page in
`licenses/SOURCE.txt`.

| Part | Where | Pinned by |
|---|---|---|
| Pylon itself, build scripts, our VLC patches | this repository at the release tag, e.g. [`v0.1.1`](https://github.com/etix-git/vplayer-mod/tree/v0.1.1) (GitHub's "Source code" archive of the release) | the tag |
| webos-native-app-kit | <https://github.com/Native-Webos/webos-native-app-kit>, also our fork <https://github.com/etix-git/webos-native-app-kit> | commit `KIT_REF` in the `Makefile` (`10d4b7a907f24f18649e8c8cd8e36cc7bc71d7f7` in v0.1.1) |
| VLC 3.0.24 | <https://code.videolan.org/videolan/vlc>, also on <https://github.com/videolan/vlc> | tag `3.0.24`, commit `6de05adcbaf2e8b85fe86aad4169393098628119`; `libvlc/patches/vlc/` applied on top |
| VLC's contribs (FFmpeg, libass, dav1d, …) | the release [`contribs-vlc-3.0.24`](https://github.com/etix-git/vplayer-mod/releases/tag/contribs-vlc-3.0.24) of this repository: every tarball the build uses | `contrib/src/*/SHA512SUMS` in VLC's source (postproc: the git commit in its `.githash`) |

## Getting all of it

```sh
git clone https://github.com/etix-git/vplayer-mod && cd vplayer-mod
git checkout v0.1.1
make full-sources    # third_party/: the kit at KIT_REF, VLC with our patches, every contrib tarball
make ipk             # builds the same package (Docker; the contribs take about an hour the first time)
```

`make full-sources` downloads and builds nothing else: it needs git, Docker and the network. The
contrib tarballs come from the `contribs-vlc-3.0.24` release first; anything it lacks comes from
VideoLAN's mirror or the project's own site, as VLC's build fetches it. Every file is checked against
VLC's SHA512SUMS either way.

If one of the places above goes away:

- the kit: our fork keeps the pinned commit:
  `make full-sources KIT_REPO=https://github.com/etix-git/webos-native-app-kit.git`;
- VLC: `make full-sources VLC_REPO=https://github.com/videolan/vlc.git`;
- the contribs: `CONTRIB_MIRROR=<URL>` names another release or folder that has `tarballs.txt` and
  the files it lists; `CONTRIB_MIRROR=` uses VLC's own sites only.

`make source-tarball TAG=vX.Y.Z` packs the repository at the tag and `third_party/` into one archive
(about 400 MB), for an offline copy.

## For the maintainer: the contrib mirror

Once per VLC version (not per Pylon release), after `make full-sources`:

```sh
make contrib-mirror    # dist/contribs-vlc-3.0.24/: 63 tarballs, postproc's .githash, tarballs.txt
gh release create contribs-vlc-3.0.24 --repo etix-git/vplayer-mod --target mod/etix \
  --title "VLC 3.0.24 contrib sources" --latest=false \
  --notes "Source tarballs of VLC 3.0.24's contribs as Pylon's build uses them. See docs/SOURCES.md." \
  dist/contribs-vlc-3.0.24/*
```

It must not be marked latest: the Homebrew Channel and `releases/latest` should keep pointing at the
app's release.
