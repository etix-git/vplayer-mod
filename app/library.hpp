// SPDX-License-Identifier: GPL-3.0-or-later
//
// Local media for the Home and Browse screens: the USB drives the TV has mounted, and the newest
// videos on them. Built on the kit's wnk/platform/files.hpp (which reads /tmp/usb on the TV).
#pragma once

#include "wnk/platform/files.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vplayer {

// The removable volumes to browse. On a desktop, VPLAYER_EXTRA_ROOT=/some/folder adds that folder as
// one more volume (for host runs and screenshots); the TV never sets it. On the TV they are named
// for people: "USB drive sda1", "CD/DVD drive sr0" (a disc scripts/usb-mount.sh mounted).
std::vector<wnk::platform::RemovableVolume> media_volumes();
// A CD/DVD drive's disc: /tmp/usb/sr0/sr0 (the kernel's names for such drives: sr0, sr1, ...).
bool is_disc_volume(const wnk::platform::RemovableVolume &v);
// The CD/DVD drives plugged in ("sr0", "sr1"), from /proc/diskstats (`text`), which lists a drive
// with or without a disc in it (/proc/partitions only shows one whose size the kernel knows).
std::vector<std::string> parse_optical_drives(const std::string &diskstats);
// The same from the TV's /proc/diskstats (the jail's /proc is the TV's); empty off the TV.
std::vector<std::string> optical_drives();

// The same mount points in the same order (to notice drives coming and going).
bool same_volumes(const std::vector<wnk::platform::RemovableVolume> &a,
                  const std::vector<wnk::platform::RemovableVolume> &b);

// The USB partitions the TV itself has mounted (/tmp/usb/<disk>/<partition>: sda1, sda2, sdb1, ...),
// read from the TV's mount table, /proc/1/mounts, which lists the TV's own paths even from inside
// the app's jail. Some may be missing from media_volumes(): the Developer Mode jail's /tmp is a
// plain bind of the TV's, so a partition is in the jail only when the TV copies it in, and the TV
// does not do that for every drive (docs/USB-DRIVES.md). When the table cannot be read, the
// partition folders under /tmp/usb (the same tmpfs inside the jail) stand in. Empty off the TV.
std::vector<wnk::platform::RemovableVolume> tv_volumes();
// The partitions in `tv` that are not in `visible` (by path): connected, but not shared with the app.
std::vector<wnk::platform::RemovableVolume> unshared_volumes(const std::vector<wnk::platform::RemovableVolume> &tv,
                                                             const std::vector<wnk::platform::RemovableVolume> &visible);
// The TV's mount table line for the mount point `path` (device, driver, options), for the log;
// empty when there is none or the table cannot be read. `readable` (optional): whether it could.
std::string tv_mount_line(const std::string &path, bool *readable = nullptr);
// For people, short (a title): "USB drive sda1 is connected" or "3 USB drives are connected".
std::string unshared_title(const std::vector<wnk::platform::RemovableVolume> &unshared);
// The partitions' names: "sda1, sda2, sdb1".
std::string unshared_names(const std::vector<wnk::platform::RemovableVolume> &unshared);
// The whole sentence: "USB drive sda1 is connected, but the TV did not share it with apps", or
// "3 USB drives are connected (sda1, sda2, sdb1), but the TV did not share them with apps".
std::string unshared_text(const std::vector<wnk::platform::RemovableVolume> &unshared);
// "A rooted TV can share it: turn on Settings → Share USB drives with root." ("them" for several).
std::string unshared_hint(const std::vector<wnk::platform::RemovableVolume> &unshared);

// The newest video files on `volumes`, newest first. Walks at most `max_depth` folders deep and
// looks at no more than `max_entries` entries in all, so a huge drive cannot stall it. Blocking:
// call it on a worker.
std::vector<wnk::platform::FileEntry> recent_videos(const std::vector<wnk::platform::RemovableVolume> &volumes,
                                                    size_t count, int max_depth = 3, size_t max_entries = 4000);

// Every file of the given kinds on `volumes` (and folders deep), in folder order. Bounded like
// recent_videos. Blocking: a worker.
std::vector<wnk::platform::FileEntry> scan_files(const std::vector<wnk::platform::RemovableVolume> &volumes,
                                                 const std::vector<wnk::platform::FileKind> &kinds, int max_depth = 4,
                                                 size_t max_entries = 20000);

// "4.2 GB", "731 MB", "12 KB".
std::string format_bytes(uint64_t bytes);
// "MKV" for "Film.mkv"; empty without an extension.
std::string extension_upper(const std::string &name);
// Discs: images (.iso, .img) and disc folders, which play through VLC's "dvd://" or "bluray://"
// access. disc_folder_mrl: the address that plays `folder` as a disc when its entries hold a
// VIDEO_TS (DVD) or BDMV (Blu-ray) folder; empty otherwise.
bool is_disc(const wnk::platform::FileEntry &e);
std::string disc_folder_mrl(const std::string &folder, const std::vector<wnk::platform::FileEntry> &entries);
// "DVD" or "BD" for a disc folder's address; empty for anything else.
std::string disc_folder_kind(const std::string &path);

// How a list is ordered (the page headers' sort button). Folders always come first.
enum class SortMode : int { Name = 0, Newest, Oldest };
// Folders first, then by name (natural order) or by modified_s (entries without a date last); equal
// dates in name order. Stable.
void sort_files(std::vector<wnk::platform::FileEntry> *entries, SortMode mode);
// Whether any entry (a folder too) has a date, so sorting by date means something: a folder of
// folders (one per film) sorts by date as well.
bool has_dates(const std::vector<wnk::platform::FileEntry> &entries);
// A date for people: "Today", "Yesterday", else "12 Mar 2026" (local time); empty for 0.
std::string date_text(int64_t seconds, int64_t now_seconds);

// The file name without its extension, for titles ("Film (2025)" for "Film (2025).mkv"); a name
// whose last dot starts no extension ("Mr. Robot") as it is.
std::string display_name(const std::string &name);
// A position for people: "4:05", "1:02:03".
std::string clock_text(int64_t ms);
// What people type for a position: "1:23:45", "83:10", "95" (seconds), "1.23.45" or "1 23 45" with
// any separators; -1 when it is not one.
int64_t parse_clock(const std::string &text);

}  // namespace vplayer
