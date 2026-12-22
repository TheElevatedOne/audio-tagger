// An audio file with its tag fields, embedded pictures and audio properties. Reading and writing go
// through TagLib; field names follow the Mp3tag convention (TITLE, ARTIST, TRACK, YEAR, ALBUMARTIST, ...).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace at {

// Separator between multiple values of one field when they are shown as text (Mp3tag style).
constexpr const char* kMultiSep = "\\\\";

struct Field {
    std::string name;  // upper case
    std::vector<std::string> values;
};

class Fields {
public:
    bool has(const std::string& name) const;
    std::string get(const std::string& name) const;  // values joined with kMultiSep
    std::string first(const std::string& name) const;
    const std::vector<std::string>* values(const std::string& name) const;
    void set(const std::string& name, const std::string& text);  // text split at kMultiSep; empty removes
    void setValues(const std::string& name, std::vector<std::string> values);
    void add(const std::string& name, const std::string& value);
    void remove(const std::string& name);
    void clear() { list_.clear(); }
    bool empty() const { return list_.empty(); }
    const std::vector<Field>& list() const { return list_; }
    bool operator==(const Fields& o) const;
    bool operator!=(const Fields& o) const { return !(*this == o); }

private:
    std::vector<Field> list_;
};

struct Picture {
    std::string mime = "image/jpeg";
    int type = 3;  // ID3v2 picture type, 3 = front cover
    std::string description;
    std::string data;
    bool operator==(const Picture& o) const {
        return mime == o.mime && type == o.type && description == o.description && data == o.data;
    }
};
const std::vector<std::string>& pictureTypeNames();  // index = type
std::string pictureTypeName(int type);
int pictureTypeFromName(const std::string& name);  // -1 if unknown
std::string imageMime(const std::string& data);    // sniffed from the bytes
bool imageSize(const std::string& data, int& w, int& h);

struct AudioInfo {
    std::string codec;      // "MPEG-1 Layer 3", "FLAC", "Opus", ...
    std::string format;     // short: MP3, FLAC, OGG, OPUS, MP4, WMA, APE, WV, MPC, WAV, AIFF, DSF, ...
    int bitrate = 0;        // kbit/s
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    double length = 0;      // seconds
    std::string mode;       // Stereo, Joint Stereo, Mono...
    bool vbr = false;
};

struct Track {
    std::string path;
    Fields fields;
    std::vector<Picture> pictures;
    AudioInfo info;
    std::string tagTypes;  // "ID3v2.3 (ID3v1)"
    long long fileSize = 0;
    long long mtime = 0;
    long long ctime = 0;
    bool readOk = false;
    std::string error;
    // Unsaved changes made in the tag panel / extended tags (GUI only).
    bool dirty = false;
    Fields savedFields;
    std::vector<Picture> savedPictures;
};

enum class Id3v1Mode { Keep, Write, Remove };

struct WriteOptions {
    int id3v2Version = 3;  // 3 or 4
    Id3v1Mode id3v1 = Id3v1Mode::Keep;
    bool removeApeFromMp3 = true;
    bool keepFileTime = false;
};

bool isSupportedFile(const std::string& path);
const std::vector<std::string>& supportedExtensions();

bool readTrack(const std::string& path, Track& t);  // fills t.error on failure
bool writeTrack(Track& t, const WriteOptions& opt, std::string& err);
// Removes all tags (or only the given types for MP3: "ID3v1", "ID3v2", "APE").
bool removeTags(Track& t, const std::vector<std::string>& types, std::string& err);

// Reads files on worker threads. progress(done, total) is called from the workers.
std::vector<Track> readTracks(const std::vector<std::string>& paths, const std::function<void(size_t, size_t)>& progress,
                              const std::atomic<bool>* cancel = nullptr);

// Lists audio files in dir (recursively if requested), sorted naturally by path.
std::vector<std::string> listAudioFiles(const std::string& dir, bool recurse);

// Standard ID3v1 genre list (with Winamp extensions).
const std::vector<std::string>& standardGenres();

}  // namespace at
