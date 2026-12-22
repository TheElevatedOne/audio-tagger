// UTF-8 text helpers (case conversion, splitting, natural sort, paths) shared by the engine.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace at {

std::string toUpper(const std::string& s);
std::string toLower(const std::string& s);
std::string asciiUpper(std::string s);
std::string asciiLower(std::string s);
std::string caseFold(const std::string& s);  // for case-insensitive comparison
bool iequals(const std::string& a, const std::string& b);
bool icontains(const std::string& hay, const std::string& needle);

// Mixed Case: first letter of every word upper, the rest lower. Words begin after any char in `begin`.
std::string capsMixed(const std::string& s, const std::string& begin = " ([{\"-/");
// First letter of every word upper, the rest unchanged.
std::string capsFirst(const std::string& s, const std::string& begin = " ([{\"-/");
// Sentence: first letter upper, the rest lower.
std::string capsSentence(const std::string& s);

std::string trim(const std::string& s);
std::string trimLeft(const std::string& s);
std::string trimRight(const std::string& s);
std::vector<std::string> split(const std::string& s, const std::string& sep);
std::string join(const std::vector<std::string>& v, const std::string& sep);
std::string replaceAll(std::string s, const std::string& from, const std::string& to);
bool startsWith(const std::string& s, const std::string& p);
bool endsWith(const std::string& s, const std::string& p);

// UTF-8 aware length and substrings (in characters).
size_t u8len(const std::string& s);
std::string u8substr(const std::string& s, long start, long count = -1);
bool validUtf8(const std::string& s);
std::string fixUtf8(const std::string& s);  // replaces invalid sequences

// Natural ("Track 2" < "Track 10"), case-insensitive comparison. <0, 0, >0.
int naturalCompare(const std::string& a, const std::string& b);

// Leading integer of a string ("03/12" -> 3). Returns def if none.
long long leadingInt(const std::string& s, long long def = 0);
bool isNumber(const std::string& s);

// Paths
std::string baseName(const std::string& path);   // file.mp3
std::string dirName(const std::string& path);    // /a/b
std::string stem(const std::string& path);       // file
std::string extension(const std::string& path);  // mp3 (no dot, as written)
std::string joinPath(const std::string& a, const std::string& b);
std::string homeDir();
std::string expandHome(const std::string& p);
std::string relativePath(const std::string& path, const std::string& base);
bool fileExists(const std::string& p);
bool isDirectory(const std::string& p);
bool makeDirs(const std::string& p);
bool readFile(const std::string& p, std::string& out);
bool writeFile(const std::string& p, const std::string& data);

std::string fmtDuration(double seconds);  // m:ss or h:mm:ss
std::string fmtSize(long long bytes);     // 3.4 MB
std::string fmtTime(long long unixTime, const char* fmt = "%Y-%m-%d %H:%M");

uint32_t crc32(const void* data, size_t n, uint32_t crc = 0);
bool fileCrc32(const std::string& path, uint32_t& crc);

}  // namespace at
