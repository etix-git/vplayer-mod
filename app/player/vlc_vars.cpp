// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/vlc_vars.hpp"

#include "player/playback.hpp"

#if VPLAYER_HAVE_LIBVLC
#include <vlc/vlc.h>
#include <vlc_common.h>
#include <vlc_stream.h>
#include <vlc_variables.h>

#include <cstring>
#endif

namespace vplayer {

#if VPLAYER_HAVE_LIBVLC
namespace {
// A string variable on the audio output(s) the player has made. VLC 3 makes a player's audio output
// with the player (lib/media_player.c), so it exists before play; it copied the player's variables
// then. Returns how many outputs took it.
int set_on_audio_outputs(vlc_object_t *player, const char *name, const char *value) {
    int n = 0;
    vlc_list_t *children = vlc_list_children(player);
    for (int i = 0; children != nullptr && i < children->i_count; ++i) {
        auto *child = static_cast<vlc_object_t *>(children->p_values[i].p_address);
        if (child != nullptr && child->obj.object_type != nullptr && std::strcmp(child->obj.object_type, "audio output") == 0 &&
            var_SetString(child, name, value) == VLC_SUCCESS)
            ++n;
    }
    if (children != nullptr) vlc_list_release(children);
    return n;
}
}  // namespace

bool set_player_int(libvlc_media_player_t *mp, const char *name, int64_t value) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_Type(obj, name) == 0 && var_Create(obj, name, VLC_VAR_INTEGER) != VLC_SUCCESS) return false;
    return var_SetInteger(obj, name, value) == VLC_SUCCESS;
}

bool set_player_string(libvlc_media_player_t *mp, const char *name, const std::string &value) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_Type(obj, name) == 0 && var_Create(obj, name, VLC_VAR_STRING) != VLC_SUCCESS) return false;
    return var_SetString(obj, name, value.c_str()) == VLC_SUCCESS;
}

int set_vout_int(libvlc_media_player_t *mp, const char *name, int64_t value) {
    if (mp == nullptr) return 0;
    // The player's video outputs are its children (src/input/resource.c makes them under it).
    int n = 0;
    vlc_list_t *children = vlc_list_children(reinterpret_cast<vlc_object_t *>(mp));
    for (int i = 0; children != nullptr && i < children->i_count; ++i) {
        auto *child = static_cast<vlc_object_t *>(children->p_values[i].p_address);
        if (child != nullptr && child->obj.object_type != nullptr && std::strcmp(child->obj.object_type, "video output") == 0 &&
            var_Type(child, name) != 0 && var_SetInteger(child, name, value) == VLC_SUCCESS)
            ++n;
    }
    if (children != nullptr) vlc_list_release(children);
    return n;
}

bool set_player_audio_filters(libvlc_media_player_t *mp, const std::string &filters) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_SetString(obj, "audio-filter", filters.c_str()) != VLC_SUCCESS) return false;
    // The output too, as libvlc_media_player_set_equalizer does.
    set_on_audio_outputs(obj, "audio-filter", filters.c_str());
    return true;
}

bool set_player_visualisation(libvlc_media_player_t *mp, const char *effect) {
    if (mp == nullptr) return false;
    // The output's "visual" (what VLC's own interfaces set): its callback picks the module (the
    // "visual" one with this effect) and restarts the audio with it.
    return set_on_audio_outputs(reinterpret_cast<vlc_object_t *>(mp), "visual", effect) > 0;
}

bool set_player_option(libvlc_media_player_t *mp, const char *name, float value) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_Type(obj, name) == 0 && var_Create(obj, name, VLC_VAR_FLOAT) != VLC_SUCCESS) return false;
    return var_SetFloat(obj, name, value) == VLC_SUCCESS;
}
bool set_player_address(libvlc_media_player_t *mp, const char *name, void *value) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_Type(obj, name) == 0 && var_Create(obj, name, VLC_VAR_ADDRESS) != VLC_SUCCESS) return false;
    return var_SetAddress(obj, name, value) == VLC_SUCCESS;
}
bool set_player_bool(libvlc_media_player_t *mp, const char *name, bool value) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    if (var_Type(obj, name) == 0 && var_Create(obj, name, VLC_VAR_BOOL) != VLC_SUCCESS) return false;
    return var_SetBool(obj, name, value) == VLC_SUCCESS;
}
bool read_with_vlc(libvlc_instance_t *vlc, const std::string &mrl, size_t max_bytes, std::string *out) {
    if (vlc == nullptr || out == nullptr) return false;
    // libVLC's instance starts with its libvlc_int_t, a VLC object (lib/libvlc_internal.h).
    auto *libvlc = *reinterpret_cast<vlc_object_t **>(vlc);
    stream_t *s = vlc_stream_NewURL(libvlc, mrl.c_str());
    if (s == nullptr) return false;
    out->clear();
    char buf[64 * 1024];
    bool ok = true;
    for (;;) {
        const ssize_t n = vlc_stream_Read(s, buf, sizeof buf);
        if (n <= 0) break;
        if (out->size() + static_cast<size_t>(n) > max_bytes) {
            ok = false;
            break;
        }
        out->append(buf, static_cast<size_t>(n));
    }
    vlc_stream_Delete(s);
    return ok;
}
bool player_has_teletext(libvlc_media_player_t *mp) {
    libvlc_media_t *m = mp != nullptr ? libvlc_media_player_get_media(mp) : nullptr;
    if (m == nullptr) return false;
    libvlc_media_track_t **tracks = nullptr;
    const unsigned n = libvlc_media_tracks_get(m, &tracks);
    bool found = false;
    for (unsigned i = 0; i < n && !found; ++i)
        found = tracks[i]->i_type == libvlc_track_text && tracks[i]->i_codec == VLC_FOURCC('t', 'e', 'l', 'x');
    if (tracks != nullptr) libvlc_media_tracks_release(tracks, n);
    libvlc_media_release(m);
    return found;
}
bool set_stereo_options(libvlc_media_player_t *mp, const AudioEffects &fx) {
    if (mp == nullptr) return false;
    vlc_object_t *obj = reinterpret_cast<vlc_object_t *>(mp);
    switch (fx.stereo) {
    case AudioEffects::Mono:
    case AudioEffects::LeftOnly:
    case AudioEffects::RightOnly: {
        // Stereo out (not the 1-channel "downmix"), both sides the mix (-1) or the side kept (0, 1).
        if (var_Type(obj, "sout-mono-downmix") == 0 && var_Create(obj, "sout-mono-downmix", VLC_VAR_BOOL) != VLC_SUCCESS)
            return false;
        var_SetBool(obj, "sout-mono-downmix", false);
        const int keep = fx.stereo == AudioEffects::Mono ? -1 : fx.stereo == AudioEffects::LeftOnly ? 0 : 1;
        return set_player_int(mp, "sout-mono-channel", keep);
    }
    case AudioEffects::Reversed:  // left in to right out (remap's index 2) and right in to left (0)
        return set_player_int(mp, "aout-remap-channel-left", 2) && set_player_int(mp, "aout-remap-channel-right", 0);
    default:
        return true;
    }
}

libvlc_equalizer_t *make_equalizer(const AudioEffects &fx) {
    if (fx.equalizer < 0) return nullptr;
    if (fx.equalizer != AudioEffects::kCustomEqualizer)
        return libvlc_audio_equalizer_new_from_preset(static_cast<unsigned>(fx.equalizer));
    libvlc_equalizer_t *eq = libvlc_audio_equalizer_new();
    if (eq == nullptr) return nullptr;
    libvlc_audio_equalizer_set_preamp(eq, fx.bands[0]);
    for (unsigned b = 0; b < 10 && b < libvlc_audio_equalizer_get_band_count(); ++b)
        libvlc_audio_equalizer_set_amp_at_index(eq, fx.bands[b + 1], b);
    return eq;
}
#else
libvlc_equalizer_t *make_equalizer(const AudioEffects &) { return nullptr; }
bool set_player_audio_filters(libvlc_media_player_t *, const std::string &) { return false; }
bool set_player_option(libvlc_media_player_t *, const char *, float) { return false; }
bool set_player_int(libvlc_media_player_t *, const char *, int64_t) { return false; }
bool set_player_string(libvlc_media_player_t *, const char *, const std::string &) { return false; }
int set_vout_int(libvlc_media_player_t *, const char *, int64_t) { return 0; }
bool set_player_address(libvlc_media_player_t *, const char *, void *) { return false; }
bool set_player_visualisation(libvlc_media_player_t *, const char *) { return false; }
bool set_stereo_options(libvlc_media_player_t *, const AudioEffects &) { return false; }
bool set_player_bool(libvlc_media_player_t *, const char *, bool) { return false; }
bool player_has_teletext(libvlc_media_player_t *) { return false; }
bool read_with_vlc(libvlc_instance_t *, const std::string &, size_t, std::string *) { return false; }
#endif

}  // namespace vplayer
