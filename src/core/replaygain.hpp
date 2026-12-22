// ReplayGain 2.0 through rsgain (https://github.com/complexlogic/rsgain): Audio Tagger decides which files
// belong together and with which options, rsgain measures the loudness and writes the tags.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "track.hpp"

namespace at {

struct ReplayGainOptions {
    // What counts as one album for the album gain.
    enum class Group { None, Folder, AlbumTag, All };
    Group group = Group::Folder;     // None = track gain only
    double target = -18.0;           // LUFS, -30 .. -5 (ReplayGain 2.0 is -18)
    char clip = 'p';                 // clipping protection: n = off, p = positive gains only, a = always
    double maxPeak = 0.0;            // dB, the peak clipping protection keeps under
    bool truePeak = false;
    bool skipExisting = false;       // leave files alone that already have ReplayGain tags
    bool lowercase = false;          // lower-case tag names (some players need them)
    bool keepFileTime = false;
    int id3v2Version = 0;            // 0 = keep the file's, 3 or 4
    char opusMode = 'd';             // d = ReplayGain tags, r = R128_*_GAIN, s = r at -23 LUFS, t/a = header gain
};

enum class ReplayGainMode { Scan, Write, Remove };  // Scan measures without touching the files

struct ReplayGainRow {
    std::string path;
    bool album = false;     // the album row of a group; path is then the group's name
    std::string loudness;   // "-9.52" (LUFS), "-∞" for silence
    std::string gain;       // "-8.48" (dB)
    std::string peak;       // linear, "0.891251"
    std::string peakDb;
    bool clipAdjusted = false;
};

struct ReplayGainGroup {
    std::string name;                 // folder, album or "" for loose tracks
    std::vector<std::string> files;
    bool album = false;               // measure an album gain for it
};

// Full path of rsgain, or "" when it is not installed.
std::string findRsgain();

// Splits the tracks into the groups rsgain is run on. A group with one file gets no album gain unless the
// user asked for everything as one album.
std::vector<ReplayGainGroup> replayGainGroups(const std::vector<const Track*>& tracks, ReplayGainOptions::Group by);

// The command line for one group (argv[0] is the program).
std::vector<std::string> rsgainCommand(const std::string& program, const ReplayGainOptions& opt, ReplayGainMode mode,
                                       const ReplayGainGroup& group);

// Reads rsgain's tab-delimited output (-O). Rows come back with the file names rsgain printed.
std::vector<ReplayGainRow> parseRsgainOutput(const std::string& text);

// True when the options are in the ranges rsgain accepts; otherwise err says which is not.
bool checkReplayGainOptions(const ReplayGainOptions& opt, std::string& err);

struct ReplayGainReport {
    std::vector<ReplayGainRow> rows;   // file rows carry the full path
    std::vector<std::string> errors;   // one line per failed group
    size_t files = 0;                  // files handed to rsgain
    size_t groupsDone = 0;
};

// Runs rsgain once per group. progress(done files, total files, group name) is called before each group and
// at the end; cancel stops between groups and ends the running one.
bool runReplayGain(const std::vector<ReplayGainGroup>& groups, const ReplayGainOptions& opt, ReplayGainMode mode,
                   ReplayGainReport& report,
                   const std::function<void(size_t, size_t, const std::string&)>& progress = nullptr,
                   const std::atomic<bool>* cancel = nullptr);

// The ReplayGain fields a track carries, for display: "track -8.48 dB, album -7.90 dB" or "".
std::string replayGainSummary(const Fields& f);

}  // namespace at
