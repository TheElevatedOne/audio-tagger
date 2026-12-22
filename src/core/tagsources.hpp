// Online tag sources (Mp3tag "Tag Sources"): MusicBrainz (no account needed, 1 request/s) and Discogs
// (search needs a personal access token). Results are mapped to Mp3tag/Picard field names.
#pragma once

#include <string>
#include <vector>

#include "track.hpp"

namespace at {

struct TsTrack {
    std::string position;  // "1", "A1"
    int disc = 1;
    std::string title;
    std::string artist;    // empty = album artist
    double length = 0;     // seconds
    Fields extra;          // MUSICBRAINZ_TRACKID, ISRC, ...
};

struct TsRelease {
    std::string source;  // "MusicBrainz", "Discogs"
    std::string id;
    std::string title, artist, date, country, label, catalog, format, barcode, url, coverUrl;
    int trackCount = 0;
    int discCount = 1;
    std::vector<TsTrack> tracks;  // empty in search results
    Fields albumFields;           // GENRE, MUSICBRAINZ_ALBUMID, ...
    std::string year() const { return date.substr(0, 4); }
};

enum class TagSource { MusicBrainz = 0, Discogs = 1 };
const char* tagSourceName(TagSource s);

struct TsConfig {
    std::string discogsToken;
    std::string mbCoverSize = "500";  // 250, 500, 1200, full
};

// Search by artist and album. An id or release URL in `album` looks the release up directly.
bool tsSearch(TagSource src, const TsConfig& cfg, const std::string& artist, const std::string& album,
              std::vector<TsRelease>& results, std::string& err);
bool tsRelease(TagSource src, const TsConfig& cfg, const std::string& id, TsRelease& r, std::string& err);
bool tsCover(const TsRelease& r, const TsConfig& cfg, Picture& pic, std::string& err);

struct TsApply {
    bool album = true;       // ALBUM, ALBUMARTIST, YEAR, GENRE, LABEL, ...
    bool title = true;
    bool artist = true;
    bool track = true;       // TRACK, DISCNUMBER, totals
    bool ids = true;         // MUSICBRAINZ_*, DISCOGS_*
    bool leadingZeros = false;
};
void applyRelease(const TsRelease& r, size_t trackIndex, Track& t, const TsApply& opt);

// Orders release tracks to files: by existing track numbers if all files have them, else by order.
std::vector<int> matchTracks(const TsRelease& r, const std::vector<const Track*>& files);

// Parsers (exposed for tests).
bool parseMbSearch(const std::string& json, std::vector<TsRelease>& out, std::string& err);
bool parseMbRelease(const std::string& json, TsRelease& r, std::string& err);
bool parseDiscogsSearch(const std::string& json, std::vector<TsRelease>& out, std::string& err);
bool parseDiscogsRelease(const std::string& json, TsRelease& r, std::string& err);

}  // namespace at
