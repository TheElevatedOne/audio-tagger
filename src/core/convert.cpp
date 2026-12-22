#include "convert.hpp"

#include <glib.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <map>

#include "textutil.hpp"

namespace at {

namespace {

std::string escapeRegex(const std::string& s) {
    gchar* e = g_regex_escape_string(s.c_str(), int(s.size()));
    std::string r = e;
    g_free(e);
    return r;
}

// Splits "%a% - %b%" into literal and field parts; '\' becomes '/'.
struct PatPart {
    bool field;
    std::string text;
};

std::vector<PatPart> splitPattern(const std::string& pattern) {
    std::vector<PatPart> parts;
    size_t i = 0;
    std::string lit;
    while (i < pattern.size()) {
        char c = pattern[i];
        if (c == '%') {
            size_t e = pattern.find('%', i + 1);
            if (e != std::string::npos && e > i + 1) {
                if (!lit.empty()) parts.push_back({false, lit});
                lit.clear();
                parts.push_back({true, asciiUpper(trim(pattern.substr(i + 1, e - i - 1)))});
                i = e + 1;
                continue;
            }
        }
        lit += c == '\\' ? '/' : c;
        i++;
    }
    if (!lit.empty()) parts.push_back({false, lit});
    return parts;
}

std::string truncateUtf8(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    return s.substr(0, n);
}

}  // namespace

GuessPattern compileGuess(const std::string& pattern) {
    GuessPattern g;
    auto parts = splitPattern(pattern);
    if (parts.empty()) {
        g.error = "Empty pattern";
        return g;
    }
    int lastField = -1;
    for (size_t i = 0; i < parts.size(); i++)
        if (parts[i].field) lastField = int(i);
    if (lastField < 0) {
        g.error = "The pattern contains no %field%";
        return g;
    }
    std::string re = "^";
    for (size_t i = 0; i < parts.size(); i++) {
        const auto& p = parts[i];
        if (p.field) {
            g.fields.push_back(p.text);
            // The last field takes the rest; earlier ones stop at the first matching separator.
            re += int(i) == lastField ? "([^/]*)" : "([^/]*?)";
        } else {
            for (char c : p.text)
                if (c == '/') g.separators++;
            re += escapeRegex(p.text);
        }
    }
    re += "$";
    g.regex = re;
    GError* err = nullptr;
    GRegex* r = g_regex_new(re.c_str(), G_REGEX_DEFAULT, G_REGEX_MATCH_DEFAULT, &err);
    if (!r) {
        g.error = err ? err->message : "Invalid pattern";
        if (err) g_error_free(err);
        return g;
    }
    g_regex_unref(r);
    g.ok = true;
    return g;
}

bool guessValues(const GuessPattern& p, const std::string& text, std::vector<std::pair<std::string, std::string>>& out) {
    out.clear();
    if (!p.ok) return false;
    GRegex* r = g_regex_new(p.regex.c_str(), G_REGEX_DEFAULT, G_REGEX_MATCH_DEFAULT, nullptr);
    if (!r) return false;
    GMatchInfo* mi = nullptr;
    bool ok = g_regex_match(r, text.c_str(), G_REGEX_MATCH_DEFAULT, &mi);
    if (ok) {
        for (size_t i = 0; i < p.fields.size(); i++) {
            gchar* v = g_match_info_fetch(mi, int(i + 1));
            std::string val = v ? v : "";
            g_free(v);
            const std::string& f = p.fields[i];
            if (f == "DUMMY" || f.empty()) continue;
            out.push_back({f, trim(val)});
        }
    }
    g_match_info_free(mi);
    g_regex_unref(r);
    return ok;
}

std::string guessSource(const std::string& path, int separators) {
    std::string s = stem(path);
    std::string d = dirName(path);
    for (int i = 0; i < separators; i++) {
        s = baseName(d) + "/" + s;
        d = dirName(d);
    }
    return s;
}

std::string formatFilename(const Track& t, const std::string& format, const RenameOptions& opt, int counter, int total) {
    ScriptEnv env;
    env.track = &t;
    env.counter = counter;
    env.total = total;
    env.filenameMode = true;
    env.folderSepReplacement = opt.folderSepReplacement;
    // Tag values must not create directories: replace both separators inside them.
    Track copy;
    const Track* src = &t;
    bool hasBackslash = false;
    for (const auto& f : t.fields.list())
        for (const auto& v : f.values)
            if (v.find('\\') != std::string::npos) hasBackslash = true;
    if (hasBackslash) {
        copy = t;
        for (const auto& f : t.fields.list()) {
            std::vector<std::string> vals;
            for (const auto& v : f.values) vals.push_back(replaceAll(v, "\\", opt.folderSepReplacement));
            copy.fields.setValues(f.name, vals);
        }
        src = &copy;
        env.track = src;
    }
    std::string r = evalScript(format, env);
    r = replaceAll(r, "\\", "/");
    if (trim(r).empty()) return "";
    bool absolute = !r.empty() && r[0] == '/';
    if (absolute) {
        // A leading '/' from an empty field ("%albumartist%/%album%" without album artist) must not move the
        // files to the root directory. It is a target path only when the format asks for one (starts with a
        // separator or an info field such as %_folderpath%) or its first directory exists.
        std::string f = trim(format);
        bool explicitRoot = !f.empty() && (f[0] == '/' || f[0] == '\\' || f.rfind("%_", 0) == 0);
        if (!explicitRoot) {
            size_t a = r.find_first_not_of('/');
            size_t b = a == std::string::npos ? std::string::npos : r.find('/', a);
            std::string first = a == std::string::npos ? "" : r.substr(a, b == std::string::npos ? std::string::npos : b - a);
            absolute = !first.empty() && b != std::string::npos && isDirectory("/" + first);
        }
    }
    std::vector<std::string> comps;
    int up = 0;  // leading ".." components of a relative format ("../../%artist%/%album%/...")
    for (auto c : split(r, "/")) {
        if (!absolute && comps.empty() && trim(c) == "..") {
            up++;
            continue;
        }
        c = trim(sanitizeFilenamePart(c, opt.windowsSafe, opt.invalidReplacement));
        if (c.empty() || c == "." || c == "..") continue;
        comps.push_back(c);
    }
    if (comps.empty()) return "";
    std::string ext = extension(t.path);
    size_t extBytes = ext.empty() ? 0 : ext.size() + 1;
    for (size_t i = 0; i < comps.size(); i++) {
        size_t limit = size_t(opt.maxComponentBytes) - (i + 1 == comps.size() ? extBytes : 0);
        comps[i] = trimRight(truncateUtf8(comps[i], limit));
    }
    std::string rel = join(comps, "/");
    if (!ext.empty()) rel += "." + ext;
    if (absolute) return "/" + rel;
    std::string base = dirName(t.path);
    for (int i = 0; i < up && base != "/"; i++) {
        if (base == "." || base == ".." || endsWith(base, "/..")) base = base == "." ? ".." : base + "/..";
        else base = dirName(base);
    }
    return joinPath(base, rel);
}

bool renameFile(const std::string& from, const std::string& to, std::string& err) {
    if (from == to) return true;
    struct stat a, b;
    if (stat(to.c_str(), &b) == 0) {
        // Only a change of case (same inode) is allowed onto an existing name.
        if (stat(from.c_str(), &a) != 0 || a.st_ino != b.st_ino || a.st_dev != b.st_dev) {
            err = "The file \"" + to + "\" already exists.";
            return false;
        }
    }
    std::string dir = dirName(to);
    if (!isDirectory(dir) && !makeDirs(dir)) {
        err = "Cannot create directory \"" + dir + "\"";
        return false;
    }
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    if (errno == EXDEV) {
        std::error_code ec;
        std::filesystem::copy_file(from, to, ec);
        if (!ec) {
            std::filesystem::remove(from, ec);
            return true;
        }
    }
    err = "File \"" + from + "\" cannot be renamed to \"" + to + "\": " + std::strerror(errno);
    return false;
}

namespace {

// Mp3tag writes the placeholders of Filename - Filename as %1, %2 ... without a closing '%'.
std::string numberedToFields(const std::string& p) {
    std::string out;
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i] == '%' && i + 1 < p.size() && p[i + 1] >= '0' && p[i + 1] <= '9') {
            size_t j = i + 1;
            while (j < p.size() && p[j] >= '0' && p[j] <= '9') j++;
            out += "%" + p.substr(i + 1, j - i - 1) + "%";
            if (j < p.size() && p[j] == '%') j++;  // already closed
            i = j - 1;
        } else {
            out += p[i];
        }
    }
    return out;
}

}  // namespace

bool filenameToFilename(const std::string& oldName, const std::string& oldPatternIn, const std::string& newPatternIn,
                        std::string& newName) {
    std::string oldPattern = numberedToFields(oldPatternIn), newPattern = numberedToFields(newPatternIn);
    GuessPattern g = compileGuess(oldPattern);
    if (!g.ok) return false;
    std::vector<std::pair<std::string, std::string>> vals;
    // Keep the untrimmed values: build the match manually.
    GRegex* r = g_regex_new(g.regex.c_str(), G_REGEX_DEFAULT, G_REGEX_MATCH_DEFAULT, nullptr);
    if (!r) return false;
    GMatchInfo* mi = nullptr;
    bool ok = g_regex_match(r, oldName.c_str(), G_REGEX_MATCH_DEFAULT, &mi);
    std::map<std::string, std::string> m;
    if (ok)
        for (size_t i = 0; i < g.fields.size(); i++) {
            gchar* v = g_match_info_fetch(mi, int(i + 1));
            m[g.fields[i]] = v ? v : "";
            g_free(v);
        }
    g_match_info_free(mi);
    g_regex_unref(r);
    if (!ok) return false;
    ScriptEnv env;
    env.extra = &m;
    newName = evalScript(newPattern, env);
    return !trim(newName).empty();
}

int textToTags(std::vector<Track*>& tracks, const std::vector<std::string>& lines, const std::string& pattern,
               std::string& err) {
    GuessPattern g = compileGuess(pattern);
    if (!g.ok) {
        err = g.error;
        return 0;
    }
    std::vector<std::string> useful;
    for (const auto& l : lines) {
        std::string t = trimRight(l);
        if (!t.empty()) useful.push_back(t);
    }
    int changed = 0;
    for (size_t i = 0; i < tracks.size() && i < useful.size(); i++) {
        std::vector<std::pair<std::string, std::string>> vals;
        if (!guessValues(g, useful[i], vals)) continue;
        for (const auto& [f, v] : vals) tracks[i]->fields.set(f, v);
        changed++;
    }
    return changed;
}

void formatField(Track& t, const std::string& field, const std::string& format, int counter, int total) {
    ScriptEnv env;
    env.track = &t;
    env.counter = counter;
    env.total = total;
    std::string v = evalScript(format, env);
    t.fields.set(field, v);
}

void autoNumber(std::vector<Track*>& tracks, const NumberingOptions& opt) {
    auto pad = [](int n, int total, bool zeros) {
        std::string s = std::to_string(n);
        if (zeros) {
            size_t w = std::max<size_t>(2, std::to_string(total).size());
            while (s.size() < w) s = "0" + s;
        }
        return s;
    };
    // Group by directory to know the totals.
    std::vector<std::string> dirs;
    std::map<std::string, int> perDir;
    for (auto* t : tracks) {
        std::string d = dirName(t->path);
        if (perDir.find(d) == perDir.end()) dirs.push_back(d);
        perDir[d]++;
    }
    int totalDiscs = opt.discPerDirectory ? int(dirs.size()) : 1;
    int track = opt.startTrack - 1, disc = opt.startDisc;
    std::string lastDir;
    bool first = true;
    for (auto* t : tracks) {
        std::string d = dirName(t->path);
        bool newDir = !first && d != lastDir;
        if (newDir) {
            if (opt.resetPerDirectory) track = opt.startTrack - 1;
            if (opt.setDisc && opt.discPerDirectory) disc++;
        }
        first = false;
        lastDir = d;
        track++;
        int total = opt.resetPerDirectory ? perDir[d] + opt.startTrack - 1 : int(tracks.size()) + opt.startTrack - 1;
        std::string tr = pad(track, total, opt.leadingZeros);
        if (opt.saveTotal) tr += "/" + pad(total, total, opt.leadingZeros);
        t->fields.set("TRACK", tr);
        if (opt.setDisc) {
            int td = totalDiscs + opt.startDisc - 1;
            std::string ds = pad(disc, td, opt.discLeadingZeros);
            if (opt.saveDiscTotal) ds += "/" + pad(td, td, opt.discLeadingZeros);
            t->fields.set("DISCNUMBER", ds);
        }
    }
}

}  // namespace at
