// Generates small silent audio files (MP3, FLAC, WAV) and a demo library with tags and covers.
// Used by the tests, the GUI self test / screenshots and `atagctl demo DIR`.
#pragma once

#include <string>

namespace at {

bool writeSilentMp3(const std::string& path, double seconds = 1.0);
bool writeSilentFlac(const std::string& path, double seconds = 1.0);
bool writeSilentWav(const std::string& path, double seconds = 1.0);
// A solid-colour PNG (rgb = 0xRRGGBB).
std::string makePng(int w, int h, unsigned rgb);

// Creates DIR/Demo Artist/... with tagged and untagged files. Existing files are overwritten.
bool makeDemoLibrary(const std::string& dir, std::string& err);

}  // namespace at
