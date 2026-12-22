#include "playlist.hpp"

#include <glib.h>

#include <map>

#include "script.hpp"
#include "textutil.hpp"

namespace at {

bool writePlaylist(const std::string& path, const std::vector<const Track*>& tracks, const PlaylistOptions& opt,
                   std::string& err) {
    std::string base = dirName(path);
    std::string out = opt.utf8Bom ? "\xEF\xBB\xBF" : "";
    if (opt.extended) out += "#EXTM3U\n";
    for (const Track* t : tracks) {
        if (opt.extended) {
            std::string artist = t->fields.first("ARTIST"), title = t->fields.first("TITLE");
            std::string disp = artist.empty() && title.empty() ? stem(t->path) : artist + " - " + title;
            out += "#EXTINF:" + std::to_string((long long)(t->info.length + 0.5)) + "," + disp + "\n";
        }
        out += (opt.relative ? relativePath(t->path, base) : t->path) + "\n";
    }
    if (!isDirectory(base)) makeDirs(base);
    if (!writeFile(path, out)) {
        err = "File \"" + path + "\" cannot be created.";
        return false;
    }
    return true;
}

std::vector<std::string> readPlaylist(const std::string& path) {
    std::vector<std::string> out;
    std::string text;
    if (!readFile(path, text)) return out;
    if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
    if (!validUtf8(text)) {
        gchar* u = g_convert(text.data(), gssize(text.size()), "UTF-8", "WINDOWS-1252", nullptr, nullptr, nullptr);
        if (u) {
            text = u;
            g_free(u);
        }
    }
    std::string base = dirName(path);
    std::string ext = asciiLower(extension(path));
    auto add = [&](std::string p) {
        p = trim(p);
        if (p.empty()) return;
        if (startsWith(p, "file://")) {
            gchar* f = g_filename_from_uri(p.c_str(), nullptr, nullptr);
            if (f) {
                p = f;
                g_free(f);
            }
        }
        p = replaceAll(p, "\\", "/");
        if (p[0] != '/') p = joinPath(base, p);
        if (fileExists(p)) out.push_back(p);
    };
    for (auto line : split(text, "\n")) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.empty()) continue;
        if (ext == "pls") {
            if (asciiLower(t.substr(0, 4)) == "file" && t.find('=') != std::string::npos) add(t.substr(t.find('=') + 1));
        } else if (ext == "cue") {
            if (asciiUpper(t.substr(0, 5)) == "FILE ") {
                std::string r = t.substr(5);
                size_t a = r.find('"'), b = r.rfind('"');
                if (a != std::string::npos && b > a) r = r.substr(a + 1, b - a - 1);
                else r = r.substr(0, r.rfind(' '));
                add(r);
            }
        } else if (t[0] != '#') {
            add(t);
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::vector<const Track*>>> planPlaylists(const std::vector<const Track*>& tracks,
                                                                             const std::string& partitionBy,
                                                                             const std::string& nameFormat,
                                                                             const std::string& baseDir, bool utf8) {
    std::vector<std::pair<std::string, std::vector<const Track*>>> out;
    std::map<std::string, size_t> index;
    for (const Track* t : tracks) {
        ScriptEnv env;
        env.track = t;
        std::string key = partitionBy.empty() ? dirName(t->path) : evalScript(partitionBy, env);
        auto it = index.find(key);
        if (it == index.end()) {
            index[key] = out.size();
            out.push_back({"", {t}});
        } else {
            out[it->second].second.push_back(t);
        }
    }
    for (auto& [name, list] : out) {
        ScriptEnv env;
        env.track = list[0];
        env.filenameMode = true;
        std::string n = replaceAll(evalScript(nameFormat.empty() ? "%_directory%" : nameFormat, env), "\\", "/");
        std::vector<std::string> comps;
        for (auto c : split(n, "/")) {
            c = trim(sanitizeFilenamePart(c, false));
            if (!c.empty() && c != "." && c != "..") comps.push_back(c);
        }
        if (comps.empty()) comps.push_back("playlist");
        std::string rel = join(comps, "/");
        std::string e = asciiLower(extension(rel));
        if (e != "m3u" && e != "m3u8") rel += utf8 ? ".m3u8" : ".m3u";
        std::string dir = baseDir.empty() ? dirName(list[0]->path) : baseDir;
        name = n.size() && n[0] == '/' ? "/" + rel : joinPath(dir, rel);
    }
    return out;
}

}  // namespace at
