// SPDX-License-Identifier: GPL-3.0-or-later
//
// What libVLC 3's public API cannot do, done as libVLC itself does it: a media player is a VLC object
// (lib/media_player_internal.h: VLC_COMMON_MEMBERS first), and its "audio-filter" variable is what
// the audio output it creates at play inherits. libvlc_media_player_set_equalizer sets it to
// "equalizer" or "": set the filters after that, and before play.
#pragma once

#include <cstdint>
#include <string>

struct libvlc_media_player_t;
struct libvlc_instance_t;
struct libvlc_equalizer_t;

namespace vplayer {

struct AudioEffects;

// `filters`: VLC audio filter modules, ':' between them ("equalizer:normvol"), on the player and on
// the audio output it already made. False without libVLC.
bool set_player_audio_filters(libvlc_media_player_t *mp, const std::string &filters);

// A module option on the player, for the objects made under it that inherit it: the audio output
// and the stream output (media options do not reach a sout's filters, whose parent is the player,
// not the input). Created when the player lacks the variable. Before play.
bool set_player_option(libvlc_media_player_t *mp, const char *name, float value);
// An integer the same way: what the player makes later inherits it (its video output, the subpicture
// unit, VLC's text renderer, which reads "freetype-color", "sub-text-scale"... for each new line:
// libvlc/patches/vlc/0011). Any time.
bool set_player_int(libvlc_media_player_t *mp, const char *name, int64_t value);
// A string the same way: "freetype-font", which VLC's text renderer reads for each new line
// (libvlc/patches/vlc/0021). Any time.
bool set_player_string(libvlc_media_player_t *mp, const char *name, const std::string &value);
// An integer on the player's video outputs ("sub-margin", "sub-position": libvlc/patches/vlc/0012),
// which hold their own copy: it applies at once. How many outputs took it.
int set_vout_int(libvlc_media_player_t *mp, const char *name, int64_t value);
// An address (a callback) the same way: "vmem-sar" (libvlc/patches/vlc/0008), which the video
// output calls with the source's sample aspect ratio.
bool set_player_address(libvlc_media_player_t *mp, const char *name, void *value);
// The stereo mode's filter settings (AudioEffects::stereo: the mono filter's "pseudo mono" with the
// side to keep, the remap filter's swapped sides), on the player before play. False without libVLC.
bool set_stereo_options(libvlc_media_player_t *mp, const AudioEffects &fx);
// A visualisation of the sound for files without video ("spectrum", "scope", ...; "" for none), on
// the player's audio output; it applies at once. False when the player has no audio output.
bool set_player_visualisation(libvlc_media_player_t *mp, const char *effect);
// A boolean option on the player the same way ("vbi-opaque": teletext pages on a black background).
bool set_player_bool(libvlc_media_player_t *mp, const char *name, bool value);
// Whether the player's media has a teletext stream (VLC's "telx": pages, not only subtitles), as far
// as the input has found its streams. False without libVLC.
bool player_has_teletext(libvlc_media_player_t *mp);
// A whole file read through VLC's access modules (smb://, nfs://, ftp://, sftp://, http://: the
// sign-ins saved for playback apply), at most `max_bytes`. Blocking: a worker's. False when it
// cannot be opened, is larger, or without libVLC.
bool read_with_vlc(libvlc_instance_t *vlc, const std::string &mrl, size_t max_bytes, std::string *out);

// The equalizer `fx` asks for (a preset, or its own bands), or null when off. The caller releases it
// (libvlc_audio_equalizer_release).
libvlc_equalizer_t *make_equalizer(const AudioEffects &fx);

}  // namespace vplayer
