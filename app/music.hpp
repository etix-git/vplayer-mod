// SPDX-License-Identifier: GPL-3.0-or-later
//
// Music from the drives, grouped the way people file it: a folder of audio files is an album, its
// parent folder the artist, and a cover image in it (cover/folder/front/albumart*.jpg|png, else the
// folder's only image) its artwork. Tags (titles, numbers, genres) are read with libVLC and kept in a
// cache file, by path, size and date, so each track is opened once. Pure parts tested on the host.
#pragma once

#include "wnk/platform/files.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct libvlc_instance_t;

namespace vplayer {

struct Album {
    std::string title;   // the folder's name
    std::string artist;  // the parent folder's name; empty at a drive's root
    std::string folder;
    std::string cover;   // an image path, or empty
    std::vector<wnk::platform::FileEntry> tracks;  // natural order
    int64_t newest_s = 0;  // its newest track's date (modified_s): the album's date for sorting
};

// The artists of `albums` (their folder's parent), natural order, each with its albums' indexes in
// the albums' order; albums at a drive's root have no artist and are left out.
struct Artist {
    std::string name;
    std::vector<size_t> albums;
};
std::vector<Artist> group_artists(const std::vector<Album> &albums);

// What a track's tags say (libVLC reads them; empty fields when it found none).
struct TrackTags {
    std::string title, artist, album, genre;
    int number = 0;
    int64_t duration_ms = 0;
};
// Reads the tags of `paths` with libVLC (local files, ~2 s at most each). Blocking: a worker; stops
// early (empty tags after) when `stop` returns true. Builds without libVLC give empty tags.
std::vector<TrackTags> read_tags(libvlc_instance_t *vlc, const std::vector<std::string> &paths,
                                 const std::function<bool()> &stop = {});
// The tracks in tag order when every track has a number, else as they are (indexes into tags).
std::vector<size_t> tag_order(const std::vector<TrackTags> &tags);

// The tags read so far, by path, with the size and date of the file they were read from.
struct CachedTags {
    int64_t size = 0, modified_s = 0;
    TrackTags tags;
};
using TagCache = std::unordered_map<std::string, CachedTags>;
// `f`'s tags in `cache`, or null when they were never read or the file changed since.
const TrackTags *cached_tags(const TagCache &cache, const wnk::platform::FileEntry &f);
void cache_tags(TagCache *cache, const wnk::platform::FileEntry &f, TrackTags tags);
std::string tag_cache_json(const TagCache &cache);
TagCache tag_cache_from_json(const std::string &json);  // empty for anything it cannot read
// Blocking (a worker): the cache file, and writing it again (atomically). Past kTagCacheMax
// entries (drives long gone) the cache starts over.
constexpr size_t kTagCacheMax = 50000;
TagCache load_tag_cache(const std::string &file);
bool save_tag_cache(const std::string &file, const TagCache &cache);

// A genre tag's genres: "Rock; Pop" is two ("R&B/Soul" one); trimmed, empty ones dropped.
std::vector<std::string> split_genres(const std::string &genre);
// The genres in the tags of `albums`' tracks, natural order (the same name in other cases is one
// genre, spelt as first found); each with its tracks as (album, track) indexes, in the albums' order
// and each album's tag order.
struct Genre {
    std::string name;
    std::vector<std::pair<size_t, size_t>> tracks;
};
std::vector<Genre> group_genres(const std::vector<Album> &albums, const TagCache &cache);

// `files`: audio files and images from scan_files. Albums in natural order of artist, then title.
std::vector<Album> build_albums(const std::vector<wnk::platform::FileEntry> &files);
// The cover among a folder's image names (lower-case comparisons); empty when none fits.
std::string pick_cover(const std::vector<std::string> &image_paths);

}  // namespace vplayer
