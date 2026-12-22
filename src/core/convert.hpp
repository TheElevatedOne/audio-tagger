// Converters: Tag - Filename, Filename - Tag, Filename - Filename, Text file - Tag, Tag - Tag,
// plus the auto-numbering wizard.
#pragma once

#include <string>
#include <vector>

#include "script.hpp"
#include "track.hpp"

namespace at {

// ---- Guessing (Filename - Tag, "Guess values" action, Text file - Tag) ----

struct GuessPattern {
    bool ok = false;
    std::string error;
    std::vector<std::string> fields;  // in order; "DUMMY" entries are ignored
    std::string regex;
    int separators = 0;  // number of '/' in the pattern (path components to match)
};
// Pattern like "%artist% - %title%" or "%artist%/%album%/%track%. %title%".
// '\' is accepted as a folder separator too (Mp3tag style).
GuessPattern compileGuess(const std::string& pattern);
// Returns field -> value pairs, empty if the text does not match.
bool guessValues(const GuessPattern& p, const std::string& text, std::vector<std::pair<std::string, std::string>>& out);
// The text Filename - Tag matches against: the file name without extension, plus as many parent
// directories as the pattern has separators.
std::string guessSource(const std::string& path, int separators);

// ---- Tag - Filename ----

struct RenameOptions {
    bool windowsSafe = false;          // also replace \ : * ? " < > |
    std::string folderSepReplacement = "-";  // replaces '/' inside tag values
    std::string invalidReplacement;    // replaces other invalid characters ("" = remove)
    int maxComponentBytes = 255;
};
// New full path for the track from a format string. Literal '/' (or '\') in the format string creates
// directories; a relative result is relative to the file's current directory. The extension is kept.
std::string formatFilename(const Track& t, const std::string& format, const RenameOptions& opt, int counter = 1,
                           int total = 1);
// Renames (creating directories). Fails if the target exists and is a different file.
bool renameFile(const std::string& from, const std::string& to, std::string& err);

// ---- Filename - Filename ----
// Old pattern "%1 - %2" captures parts of the file name, new pattern "%2 - %1" rearranges them.
bool filenameToFilename(const std::string& oldName, const std::string& oldPattern, const std::string& newPattern,
                        std::string& newName);

// ---- Text file - Tag ----
// Applies one line per file (in order). Returns the number of files changed.
int textToTags(std::vector<Track*>& tracks, const std::vector<std::string>& lines, const std::string& pattern,
               std::string& err);

// ---- Tag - Tag ----
// Sets field to the format string result for every track (fields may be "_FILENAME" handled by the caller).
void formatField(Track& t, const std::string& field, const std::string& format, int counter, int total);

// ---- Auto-numbering wizard ----
struct NumberingOptions {
    int startTrack = 1;
    bool leadingZeros = false;
    bool saveTotal = false;            // "3/12"
    bool resetPerDirectory = true;
    bool setDisc = false;
    int startDisc = 1;
    bool discPerDirectory = true;      // next disc on change of directory
    bool discLeadingZeros = false;
    bool saveDiscTotal = false;
};
void autoNumber(std::vector<Track*>& tracks, const NumberingOptions& opt);

}  // namespace at
