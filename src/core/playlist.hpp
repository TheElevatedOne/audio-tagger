// M3U / M3U8 playlists: writing (Ctrl+P, playlist generator) and reading (Load playlist).
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "track.hpp"

namespace at {

struct PlaylistOptions {
    bool extended = true;  // #EXTM3U / #EXTINF lines
    bool relative = true;  // paths relative to the playlist
    bool utf8Bom = false;
};

bool writePlaylist(const std::string& path, const std::vector<const Track*>& tracks, const PlaylistOptions& opt,
                   std::string& err);
// Absolute paths of the entries of an .m3u/.m3u8/.pls/.cue file (missing files are skipped).
std::vector<std::string> readPlaylist(const std::string& path);

// Playlist generator: one playlist per distinct value of partitionBy; file names from nameFormat
// (evaluated with the first file of each group, relative to baseDir or the files' directory).
std::vector<std::pair<std::string, std::vector<const Track*>>> planPlaylists(const std::vector<const Track*>& tracks,
                                                                             const std::string& partitionBy,
                                                                             const std::string& nameFormat,
                                                                             const std::string& baseDir, bool utf8);

}  // namespace at
