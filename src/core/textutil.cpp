#include "textutil.hpp"

#include <glib.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

namespace at {

namespace {

std::string fromG(gchar* s) {
    std::string r = s ? s : "";
    g_free(s);
    return r;
}

}  // namespace

std::string toUpper(const std::string& s) { return fromG(g_utf8_strup(s.c_str(), gssize(s.size()))); }
std::string toLower(const std::string& s) { return fromG(g_utf8_strdown(s.c_str(), gssize(s.size()))); }

std::string asciiUpper(std::string s) {
    for (auto& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 32);
    return s;
}

std::string asciiLower(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

std::string caseFold(const std::string& s) { return fromG(g_utf8_casefold(s.c_str(), gssize(s.size()))); }

bool iequals(const std::string& a, const std::string& b) {
    if (a.size() == b.size() && a == b) return true;
    return caseFold(a) == caseFold(b);
}

bool icontains(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    return caseFold(hay).find(caseFold(needle)) != std::string::npos;
}

namespace {

// Applies f(index, char, wordStart) over the unicode characters of s.
template <class F>
std::string mapChars(const std::string& s, const std::string& begin, F f) {
    std::string out;
    out.reserve(s.size());
    bool wordStart = true;
    for (const char* p = s.c_str(); *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char_validated(p, -1);
        if (c == gunichar(-1) || c == gunichar(-2)) {
            out += *p;
            continue;
        }
        gunichar r = f(c, wordStart);
        char buf[8];
        int n = g_unichar_to_utf8(r, buf);
        out.append(buf, size_t(n));
        // A word begins after a separator character.
        std::string ch(p, size_t(g_utf8_next_char(p) - p));
        wordStart = begin.find(ch) != std::string::npos || g_unichar_isspace(c);
    }
    return out;
}

}  // namespace

std::string capsMixed(const std::string& s, const std::string& begin) {
    return mapChars(s, begin, [](gunichar c, bool ws) { return ws ? g_unichar_totitle(c) : g_unichar_tolower(c); });
}

std::string capsFirst(const std::string& s, const std::string& begin) {
    return mapChars(s, begin, [](gunichar c, bool ws) { return ws ? g_unichar_totitle(c) : c; });
}

std::string capsSentence(const std::string& s) {
    bool first = true;
    return mapChars(s, "", [&](gunichar c, bool) {
        if (first && g_unichar_isalpha(c)) {
            first = false;
            return g_unichar_totitle(c);
        }
        if (g_unichar_isalpha(c)) first = false;
        return g_unichar_tolower(c);
    });
}

std::string trimLeft(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
    return s.substr(i);
}

std::string trimRight(const std::string& s) {
    size_t n = s.size();
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
    return s.substr(0, n);
}

std::string trim(const std::string& s) { return trimLeft(trimRight(s)); }

std::vector<std::string> split(const std::string& s, const std::string& sep) {
    std::vector<std::string> out;
    if (sep.empty()) {
        out.push_back(s);
        return out;
    }
    size_t pos = 0;
    for (;;) {
        size_t f = s.find(sep, pos);
        if (f == std::string::npos) {
            out.push_back(s.substr(pos));
            break;
        }
        out.push_back(s.substr(pos, f - pos));
        pos = f + sep.size();
    }
    return out;
}

std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) out += sep;
        out += v[i];
    }
    return out;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
bool endsWith(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

size_t u8len(const std::string& s) {
    if (!g_utf8_validate(s.c_str(), gssize(s.size()), nullptr)) return s.size();
    return size_t(g_utf8_strlen(s.c_str(), gssize(s.size())));
}

std::string u8substr(const std::string& s, long start, long count) {
    if (!g_utf8_validate(s.c_str(), gssize(s.size()), nullptr)) {
        if (start < 0) start = 0;
        if (size_t(start) >= s.size()) return "";
        return count < 0 ? s.substr(size_t(start)) : s.substr(size_t(start), size_t(count));
    }
    long len = long(g_utf8_strlen(s.c_str(), gssize(s.size())));
    if (start < 0) start = 0;
    if (start >= len) return "";
    if (count < 0 || start + count > len) count = len - start;
    const char* a = g_utf8_offset_to_pointer(s.c_str(), start);
    const char* b = g_utf8_offset_to_pointer(a, count);
    return std::string(a, size_t(b - a));
}

bool validUtf8(const std::string& s) { return g_utf8_validate(s.c_str(), gssize(s.size()), nullptr); }

std::string fixUtf8(const std::string& s) {
    if (validUtf8(s)) return s;
    return fromG(g_utf8_make_valid(s.c_str(), gssize(s.size())));
}

int naturalCompare(const std::string& a, const std::string& b) {
    std::string fa = caseFold(a), fb = caseFold(b);
    size_t i = 0, j = 0;
    while (i < fa.size() && j < fb.size()) {
        unsigned char ca = (unsigned char)fa[i], cb = (unsigned char)fb[j];
        if (ca >= '0' && ca <= '9' && cb >= '0' && cb <= '9') {
            size_t si = i, sj = j;
            while (si < fa.size() && fa[si] == '0') si++;
            while (sj < fb.size() && fb[sj] == '0') sj++;
            size_t ei = si, ej = sj;
            while (ei < fa.size() && fa[ei] >= '0' && fa[ei] <= '9') ei++;
            while (ej < fb.size() && fb[ej] >= '0' && fb[ej] <= '9') ej++;
            if (ei - si != ej - sj) return (ei - si) < (ej - sj) ? -1 : 1;
            int c = fa.compare(si, ei - si, fb, sj, ej - sj);
            if (c) return c < 0 ? -1 : 1;
            i = ei;
            j = ej;
            continue;
        }
        if (ca != cb) return ca < cb ? -1 : 1;
        i++;
        j++;
    }
    if (i < fa.size()) return 1;
    if (j < fb.size()) return -1;
    return a.compare(b) < 0 ? -1 : (a == b ? 0 : 1);
}

long long leadingInt(const std::string& s, long long def) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    if (i >= s.size() || s[i] < '0' || s[i] > '9') return def;
    long long v = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        if (v > (1LL << 60)) break;
        i++;
    }
    return neg ? -v : v;
}

bool isNumber(const std::string& s) {
    std::string t = trim(s);
    if (t.empty()) return false;
    size_t i = (t[0] == '-' || t[0] == '+') ? 1 : 0;
    if (i >= t.size()) return false;
    for (; i < t.size(); i++)
        if (t[i] < '0' || t[i] > '9') return false;
    return true;
}

std::string baseName(const std::string& path) {
    size_t p = path.find_last_of('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string dirName(const std::string& path) {
    size_t p = path.find_last_of('/');
    if (p == std::string::npos) return ".";
    if (p == 0) return "/";
    return path.substr(0, p);
}

std::string stem(const std::string& path) {
    std::string b = baseName(path);
    size_t p = b.find_last_of('.');
    return (p == std::string::npos || p == 0) ? b : b.substr(0, p);
}

std::string extension(const std::string& path) {
    std::string b = baseName(path);
    size_t p = b.find_last_of('.');
    return (p == std::string::npos || p == 0) ? "" : b.substr(p + 1);
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (b[0] == '/') return b;
    return a.back() == '/' ? a + b : a + "/" + b;
}

std::string homeDir() { return g_get_home_dir(); }

std::string expandHome(const std::string& p) {
    if (p == "~") return homeDir();
    if (startsWith(p, "~/")) return homeDir() + p.substr(1);
    return p;
}

std::string relativePath(const std::string& path, const std::string& base) {
    std::vector<std::string> a = split(path, "/"), b = split(base, "/");
    size_t i = 0;
    while (i < a.size() && i < b.size() && a[i] == b[i]) i++;
    if (i <= 1 && !path.empty() && path[0] == '/' && !(base.size() > 1)) return path;
    std::string out;
    for (size_t k = i; k < b.size(); k++)
        if (!b[k].empty()) out += "../";
    for (size_t k = i; k < a.size(); k++) {
        out += a[k];
        if (k + 1 < a.size()) out += "/";
    }
    return out;
}

bool fileExists(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

bool isDirectory(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool makeDirs(const std::string& p) { return g_mkdir_with_parents(p.c_str(), 0755) == 0; }

bool readFile(const std::string& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool writeFile(const std::string& p, const std::string& data) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), std::streamsize(data.size()));
    return bool(f);
}

std::string fmtDuration(double seconds) {
    long long s = (long long)(seconds + 0.5);
    char b[32];
    if (s >= 3600)
        std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", s / 3600, (s / 60) % 60, s % 60);
    else
        std::snprintf(b, sizeof b, "%lld:%02lld", s / 60, s % 60);
    return b;
}

std::string fmtSize(long long bytes) {
    char b[32];
    if (bytes < 1024)
        std::snprintf(b, sizeof b, "%lld B", bytes);
    else if (bytes < 1024 * 1024)
        std::snprintf(b, sizeof b, "%.1f KB", bytes / 1024.0);
    else if (bytes < 1024LL * 1024 * 1024)
        std::snprintf(b, sizeof b, "%.2f MB", bytes / 1048576.0);
    else
        std::snprintf(b, sizeof b, "%.2f GB", bytes / 1073741824.0);
    return b;
}

std::string fmtTime(long long unixTime, const char* fmt) {
    time_t t = time_t(unixTime);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char b[64];
    std::strftime(b, sizeof b, fmt, &tmv);
    return b;
}

uint32_t crc32(const void* data, size_t n, uint32_t crc) {
    struct Table {
        uint32_t t[256];
        Table() {
            for (uint32_t i = 0; i < 256; i++) {
                uint32_t c = i;
                for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                t[i] = c;
            }
        }
    };
    static const Table tab;  // thread-safe initialisation
    const uint32_t* table = tab.t;
    crc = ~crc;
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; i++) crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

bool fileCrc32(const std::string& path, uint32_t& crc) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    crc = 0;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) crc = crc32(buf, n, crc);
    std::fclose(f);
    return true;
}

}  // namespace at
