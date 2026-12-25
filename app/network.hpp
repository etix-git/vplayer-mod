// SPDX-License-Identifier: GPL-3.0-or-later
//
// Network media through libVLC: servers found on the local network, folders on them, and saved
// servers and addresses.
//
//   discovery  libVLC's LAN services discoverers (UPnP/DLNA media servers; mDNS for SMB, NFS, FTP and
//              SFTP servers that advertise themselves), started with the browser, read when asked
//   listing    a location (smb://nas/films/, upnp://..., ftp://..., nfs://...) is parsed by libVLC
//              with network access and interaction allowed: its sub-items are the folder's entries.
//              Sign-in requests reach the app through libVLC's dialog API (vlc_dialogs.hpp).
//   saved      servers the viewer added by address, and recently opened stream addresses, in the
//              app's key/value store (JSON)
//
// Builds without libVLC (the host build) get a demo browser with made-up servers and folders, for
// the UI and its tests.
//
// Threading: servers() from any thread; list() blocks (a worker), cancellable.
#pragma once

#include "library.hpp"

#include "wnk/async/async.hpp"
#include "wnk/platform/files.hpp"
#include "wnk/storage/kv.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct libvlc_instance_t;

namespace vplayer {

struct NetEntry {
    enum class Kind : uint8_t { Server, Folder, Video, Audio, Subtitle, Media, Image, Other };
    std::string name;
    std::string mrl;     // what libVLC opens (and lists, for servers and folders)
    Kind kind = Kind::Other;
    std::string detail;  // "SMB share", "DLNA media server", ...
    std::vector<std::string> subtitles;  // subtitle files beside it, as VLC matched them (their MRLs)
    // The item's date (seconds since the epoch, UTC), 0 when the server gave none. SMB, NFS, SFTP,
    // FTP and file:// listings: the modified time, folders included (libvlc_media_get_filestat, from
    // our libVLC patches 0011/0012; FTP only when the server lists with MLSD, not NLST). DLNA: the
    // item's dc:date (VLC's Date meta), which depends on the server (MiniDLNA: the file's; Plex,
    // Jellyfin: the release). Shares and exports carry none.
    int64_t date_s = 0;
    bool playable() const { return kind == Kind::Video || kind == Kind::Audio || kind == Kind::Media; }
};

// Sign-ins and questions on screen (VlcDialogs keeps it).
inline std::atomic<int> questions_open{0};

// The time a folder listing has had from its server. The time the viewer takes to answer a sign-in
// or a question is not the server's: the limit starts again after each answer.
class ListDeadline {
 public:
    explicit ListDeadline(int limit_ms) : limit_ms_(limit_ms) {}
    // Adds `step_ms`; true once the server has had the whole limit.
    bool passed(int step_ms, bool waiting_for_viewer) {
        used_ms_ = waiting_for_viewer ? 0 : used_ms_ + step_ms;
        return used_ms_ >= limit_ms_;
    }

 private:
    int limit_ms_;
    int used_ms_ = 0;
};

class NetworkBrowser {
 public:
    virtual ~NetworkBrowser() = default;
    // Servers found so far (discovery keeps running while the browser lives).
    virtual std::vector<NetEntry> servers() = 0;
    // The entries of `mrl`, folders first then files, natural order. Blocking. False with a reason.
    virtual bool list(const std::string &mrl, std::vector<NetEntry> *out, std::string *error,
                      const wnk::async::CancellationToken &cancel) = 0;
};

// libVLC's browser when `vlc` is set, else the demo one.
std::unique_ptr<NetworkBrowser> make_network_browser(libvlc_instance_t *vlc);

// The entries of a network folder through libVLC, without starting discovery. Blocking. `interact`:
// VLC may ask (a sign-in); else a folder needing one fails.
// `show_all`: also the files VLC's listing leaves out (subtitles, pictures: its ignore-filetypes).
bool list_network_folder(libvlc_instance_t *vlc, const std::string &mrl, std::vector<NetEntry> *out, std::string *error,
                         const wnk::async::CancellationToken &cancel, bool interact = true, bool show_all = false);
// The subtitle files beside a network video: its folder listed (no questions asked), and the files
// VLC's listing matched to it (VLC 3 adds them to what plays only for local files). Call once the
// video plays (VLC then holds its sign-in). Blocking (a worker). Empty without libVLC.
std::vector<std::string> find_sidecar_subtitles(libvlc_instance_t *vlc, const std::string &video_mrl,
                                                const wnk::async::CancellationToken &cancel);

// ---- helpers (pure, tested on the host) ----

// "smb://nas/Films%20HD/" → "Films HD"; the host for a bare server ("smb://nas/" → "nas").
std::string mrl_display_name(const std::string &mrl);
// "smb://nas/films/a.mkv" → "smb://nas/films/"; "" at a server's root.
std::string mrl_parent(const std::string &mrl);
// The scheme in capitals for people: "SMB", "NFS", "FTP", "SFTP", "DLNA" (upnp), "HTTP"...
std::string mrl_protocol(const std::string &mrl);
// Whether people's input looks like something libVLC can open ("http://", "smb://", "rtsp://"...).
bool looks_like_url(const std::string &text);
// What an entry is from its name (extension) and whether libVLC called it a folder.
NetEntry::Kind net_kind(const std::string &name, bool folder);
// A DLNA dc:date ("2024", "2024-03-12", "2024-03-12T20:15:00", with ".123", "Z" or "+02:00") as
// seconds since the epoch (UTC); 0 when it is not one.
int64_t parse_dlna_date(const std::string &text);
// Folders and servers first, then by name (natural order) or date (entries without one last).
void sort_net_entries(std::vector<NetEntry> *entries, SortMode mode);
// Whether any entry (a folder too, not a server) has a date.
bool net_has_dates(const std::vector<NetEntry> &entries);
// For the player: the entry as a FileEntry whose path is the MRL.
wnk::platform::FileEntry to_file_entry(const NetEntry &e);
// The file name of something to play: a URL's last path segment, decoded, without its query
// (TorrServer's "/stream/Film.mkv?link=...&play" → "Film.mkv"); a local path's file name as it is.
std::string location_name(const std::string &location);

// ---- launch parameters ----

struct LaunchQueue {
    std::vector<wnk::platform::FileEntry> queue;  // empty: no usable list, "play" plays alone
    size_t index = 0;                             // where "play" is in it
    std::string group;                            // the caller's name for the list ("group")
    int64_t at_ms = -1;                           // where to start queue[index], -1: its resume point
    // External subtitle files the caller gave: (an entry's path, the subtitle file's path or URL).
    std::vector<std::pair<std::string, std::string>> subtitles;
    bool pictures = false;                        // the queue is pictures, for the viewer (payload)
};
// The list of a {"play": url, "queue": [{"url": ..., "title": ...} or url, ...], "index": n,
// "group": "..."} launch (Lampa's plugin: a series' episodes on TorrServer). Each entry is named by
// its "title", else by its file name. `index` is "play"'s place: "index" when that entry is "play",
// else the first entry that is. `queue` stays empty when the list is missing or malformed, or does
// not hold "play": the caller plays "play" alone, as before.
LaunchQueue parse_launch_queue(const std::string &params_json);
// The launch parameters of the TV's own player, as Lampa's "WebOS" player, the TV's DLNA renderer
// (dmr) and its USB manager (asm) send them to com.webos.app.mediadiscovery/photovideo:
// {"payload": [{"fullPath": url or path, "fileName": ..., "mediaType": "VIDEO"|"AUDIO"|"PHOTO",
// "lastPlayPosition": seconds or -1, "subtitle": url or "", ...}], "startIndex": n}. "startIndex" (or
// "index") is the one to start (the first with a path from there, else the first). When it is a
// picture ("PHOTO", "IMAGE", or a picture's name without a type), the queue is the payload's pictures
// for the viewer (`pictures`); else its other files for the player, its "lastPlayPosition" (seconds,
// as Lampa sends it) the start point. Entries are named by "fileName"'s last part, else by their own.
// `queue` stays empty without a payload or anything in it.
LaunchQueue parse_payload_launch(const std::string &params_json);

// ---- saved servers and addresses ----

struct SavedPlaces {
    std::vector<NetEntry> servers;      // kind Server
    std::vector<std::string> urls;      // newest first, at most 10
};
SavedPlaces load_saved_places(wnk::storage::KeyValueStore *store);
bool save_saved_places(wnk::storage::KeyValueStore *store, const SavedPlaces &places);
std::string saved_places_json(const SavedPlaces &places);
SavedPlaces saved_places_from_json(const std::string &json);
void remember_url(SavedPlaces *places, const std::string &url);

}  // namespace vplayer
