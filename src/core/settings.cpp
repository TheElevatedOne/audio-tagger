#include "settings.hpp"

#include <cstdio>
#include <glib.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#include "textutil.hpp"

namespace at {

const char* appVersion() { return AT_VERSION; }

bool IniFile::load(const std::string& path) {
    std::string text;
    if (!readFile(path, text)) return false;
    if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
    std::string section;
    for (auto line : split(text, "\n")) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = t.substr(1, t.size() - 2);
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        // Values are kept verbatim: leading spaces matter in format strings.
        data_[section][trim(line.substr(0, eq))] = line.substr(eq + 1);
    }
    return true;
}

bool IniFile::save(const std::string& path) const {
    std::ostringstream s;
    for (const auto& [sec, kv] : data_) {
        s << "[" << sec << "]\n";
        for (const auto& [k, v] : kv) s << k << "=" << v << "\n";
        s << "\n";
    }
    std::string tmp = path + ".tmp";
    if (!writeFile(tmp, s.str())) return false;
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

std::string IniFile::get(const std::string& section, const std::string& key, const std::string& def) const {
    auto a = data_.find(section);
    if (a == data_.end()) return def;
    auto b = a->second.find(key);
    return b == a->second.end() ? def : b->second;
}

bool IniFile::has(const std::string& section, const std::string& key) const {
    auto a = data_.find(section);
    return a != data_.end() && a->second.count(key);
}

int IniFile::getInt(const std::string& section, const std::string& key, int def) const {
    std::string v = trim(get(section, key));
    return v.empty() ? def : std::atoi(v.c_str());
}

bool IniFile::getBool(const std::string& section, const std::string& key, bool def) const {
    std::string v = asciiLower(trim(get(section, key)));
    if (v.empty()) return def;
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

void IniFile::set(const std::string& section, const std::string& key, const std::string& value) {
    data_[section][key] = replaceAll(replaceAll(value, "\r", ""), "\n", " ");
}
void IniFile::set(const std::string& section, const std::string& key, int value) { set(section, key, std::to_string(value)); }
void IniFile::set(const std::string& section, const std::string& key, bool value) {
    set(section, key, std::string(value ? "true" : "false"));
}

void IniFile::clearSection(const std::string& section) { data_.erase(section); }

std::vector<std::string> IniFile::keys(const std::string& section) const {
    std::vector<std::string> out;
    auto a = data_.find(section);
    if (a != data_.end())
        for (const auto& [k, v] : a->second) out.push_back(k);
    return out;
}

std::vector<Column> defaultColumns() {
    return {
        {"Filename", "%_filename_ext%", "", 240, true, false},
        {"Path", "%_folderpath%", "", 220, true, false},
        {"Tag", "%_tag%", "", 110, true, false},
        {"Title", "%title%", "", 200, true, false},
        {"Artist", "%artist%", "", 150, true, false},
        {"Album", "%album%", "", 150, true, false},
        {"Track", "%track%", "$num(%track%,4)", 55, true, true},
        {"Year", "%year%", "", 55, true, false},
        {"Genre", "%genre%", "", 100, true, false},
        {"Comment", "%comment%", "", 140, true, false},
        {"Album Artist", "%albumartist%", "", 140, true, false},
        {"Composer", "%composer%", "", 120, false, false},
        {"Discnumber", "%discnumber%", "$num(%discnumber%,4)", 80, true, true},
        {"Codec", "%_codec%", "", 120, false, false},
        {"Bitrate", "$if(%_bitrate%,%_bitrate% kbps,)", "$num(%_bitrate%,6)", 80, false, true},
        {"Frequency", "%_samplerate%", "$num(%_samplerate%,7)", 80, false, true},
        {"Length", "%_length%", "$num(%_length_seconds%,8)", 65, true, true},
        {"Size", "%_file_size%", "$num(%_file_size_bytes%,14)", 80, false, true},
        {"Modified", "%_file_mod_datetime%", "", 140, false, false},
        {"Cover", "%_cover_size%", "", 80, false, false},
    };
}

std::vector<PanelField> defaultPanelFields() {
    return {
        {"Title", "TITLE", "Full", 1},           {"Artist", "ARTIST", "Full", 1},
        {"Album", "ALBUM", "Full", 1},           {"Year", "YEAR", "Small", 1},
        {"Track", "TRACK", "Small", 1},          {"Genre", "GENRE", "Small", 1},
        {"Comment", "COMMENT", "Full", 1},       {"Album Artist", "ALBUMARTIST", "Full", 1},
        {"Composer", "COMPOSER", "Full", 1},     {"Discnumber", "DISCNUMBER", "Small", 1},
        {"Filename", "_FILENAME", "Full", 1},    {"Cover", "_COVER", "Full", 1},
    };
}

const std::vector<std::string>& panelFieldSizes() {
    static const std::vector<std::string> s = {"Full", "Large", "Medium", "Small", "Tiny"};
    return s;
}

int panelFieldSpan(const std::string& size) {
    std::string s = asciiLower(trim(size));
    if (s == "large") return 9;
    if (s == "medium") return 6;
    if (s == "small") return 4;
    if (s == "tiny") return 3;
    return 12;
}

void AppSettings::remember(const std::string& key, const std::string& value) {
    if (value.empty()) return;
    auto& v = history[key];
    v.erase(std::remove(v.begin(), v.end(), value), v.end());
    v.insert(v.begin(), value);
    if (v.size() > 30) v.resize(30);
}

std::vector<std::string> AppSettings::historyOf(const std::string& key, const std::vector<std::string>& defaults) const {
    std::vector<std::string> out;
    auto it = history.find(key);
    if (it != history.end()) out = it->second;
    for (const auto& d : defaults)
        if (std::find(out.begin(), out.end(), d) == out.end()) out.push_back(d);
    return out;
}

void AppSettings::load(const IniFile& ini) {
    favoriteDir = ini.get("general", "favorite_dir", favoriteDir);
    startDir = StartDir(ini.getInt("general", "start_dir", int(startDir)));
    lastDir = ini.get("general", "last_dir", lastDir);
    subdirectories = ini.getBool("general", "subdirectories", subdirectories);
    naturalSort = ini.getBool("general", "natural_sort", naturalSort);
    autosaveOnSelect = ini.getBool("general", "autosave_on_select", autosaveOnSelect);
    selectNextOnEdit = ini.getBool("general", "select_next_on_edit", selectNextOnEdit);
    showDirInTitle = ini.getBool("general", "show_dir_in_title", showDirInTitle);
    gridLines = ini.getBool("general", "grid_lines", gridLines);
    confirmRemoveTags = ini.getBool("messages", "remove_tags", confirmRemoveTags);
    confirmDeleteFiles = ini.getBool("messages", "delete_files", confirmDeleteFiles);
    confirmUnsaved = ini.getBool("messages", "unsaved", confirmUnsaved);
    showSaveSummary = ini.getBool("messages", "after_save", showSaveSummary);

    write.id3v2Version = ini.getInt("tags", "id3v2_version", write.id3v2Version) == 4 ? 4 : 3;
    std::string v1 = ini.get("tags", "id3v1", "keep");
    write.id3v1 = v1 == "write" ? Id3v1Mode::Write : v1 == "remove" ? Id3v1Mode::Remove : Id3v1Mode::Keep;
    write.removeApeFromMp3 = ini.getBool("tags", "remove_ape_from_mp3", write.removeApeFromMp3);
    write.keepFileTime = ini.getBool("tags", "keep_file_time", write.keepFileTime);
    coverFilename = ini.get("tags", "cover_filename", coverFilename);
    std::string g = ini.get("tags", "user_genres");
    userGenres.clear();
    for (const auto& x : split(g, ";"))
        if (!trim(x).empty()) userGenres.push_back(trim(x));
    onlyUserGenres = ini.getBool("tags", "only_user_genres", onlyUserGenres);

    rename.windowsSafe = ini.getBool("filenames", "windows_safe", rename.windowsSafe);
    rename.folderSepReplacement = ini.get("filenames", "folder_separator_replacement", rename.folderSepReplacement);
    rename.invalidReplacement = ini.get("filenames", "invalid_replacement", rename.invalidReplacement);

    int nc = ini.getInt("columns", "count", 0);
    if (nc > 0) {
        columns.clear();
        for (int i = 0; i < nc; i++) {
            auto p = split(ini.get("columns", "c" + std::to_string(i)), "\x1f");
            if (p.size() < 6) continue;
            columns.push_back({p[0], p[1], p[2], std::atoi(p[3].c_str()), p[4] == "1", p[5] == "1"});
        }
        if (columns.empty()) columns = defaultColumns();
    }
    int np = ini.getInt("panel", "count", 0);
    // Panels saved before field sizes existed get the new default layout.
    if (ini.getInt("panel", "version", 1) < 2) np = 0;
    if (np > 0) {
        panelFields.clear();
        for (int i = 0; i < np; i++) {
            auto p = split(ini.get("panel", "f" + std::to_string(i)), "\x1f");
            if (p.size() < 2) continue;
            PanelField f{p[0], p[1], "Full", 1};
            if (p.size() > 2 && !p[2].empty()) f.size = p[2];
            if (p.size() > 3) f.rows = std::max(1, std::min(20, int(leadingInt(p[3], 1))));
            panelFields.push_back(f);
        }
        if (panelFields.empty()) panelFields = defaultPanelFields();
    }
    showTagPanel = ini.getBool("view", "tag_panel", showTagPanel);
    showCover = ini.getBool("view", "cover", showCover);
    panelWidth = ini.getInt("view", "panel_width", panelWidth);
    winW = ini.getInt("view", "width", winW);
    winH = ini.getInt("view", "height", winH);
    winMaximized = ini.getBool("view", "maximized", winMaximized);
    sortColumn = ini.getInt("view", "sort_column", sortColumn);
    sortDescending = ini.getBool("view", "sort_descending", sortDescending);

    playlistExtended = ini.getBool("playlist", "extended", playlistExtended);
    playlistRelative = ini.getBool("playlist", "relative", playlistRelative);
    playlistUtf8 = ini.getBool("playlist", "utf8", playlistUtf8);
    playlistName = ini.get("playlist", "name", playlistName);
    {
        // Numbers with fractions are kept as text, so they survive any locale.
        ReplayGainOptions d;
        ReplayGainOptions& r = replayGain;
        r.group = ReplayGainOptions::Group(std::clamp(ini.getInt("replaygain", "group", int(r.group)), 0, 3));
        r.target = std::atof(ini.get("replaygain", "target", "-18").c_str());
        std::string clip = ini.get("replaygain", "clip", "p");
        r.clip = clip.empty() ? 'p' : clip[0];
        r.maxPeak = std::atof(ini.get("replaygain", "max_peak", "0").c_str());
        r.truePeak = ini.getBool("replaygain", "true_peak", r.truePeak);
        r.skipExisting = ini.getBool("replaygain", "skip_existing", r.skipExisting);
        r.lowercase = ini.getBool("replaygain", "lowercase", r.lowercase);
        std::string opus = ini.get("replaygain", "opus_mode", "d");
        r.opusMode = opus.empty() ? 'd' : opus[0];
        std::string err;
        if (!checkReplayGainOptions(r, err)) r = d;   // a hand-edited file must not break every scan
    }

    mbCoverSize = ini.get("tagsources", "musicbrainz_cover_size", mbCoverSize);
    discogsToken = ini.get("tagsources", "discogs_token", discogsToken);
    tsWriteCover = ini.getBool("tagsources", "write_cover", tsWriteCover);

    exportTemplate = ini.get("export", "template", exportTemplate);
    exportDir = ini.get("export", "dir", exportDir);

    tools.clear();
    for (int i = 0; i < 50; i++) {
        std::string t = ini.get("tools", "t" + std::to_string(i));
        if (t.empty()) break;
        tools.push_back(t);
    }
    history.clear();
    for (const auto& k : ini.keys("history")) {
        auto vals = split(ini.get("history", k), "\x1f");
        vals.erase(std::remove(vals.begin(), vals.end(), std::string()), vals.end());
        history[k] = vals;
    }
}

void AppSettings::store(IniFile& ini) const {
    ini.set("general", "favorite_dir", favoriteDir);
    ini.set("general", "start_dir", int(startDir));
    ini.set("general", "last_dir", lastDir);
    ini.set("general", "subdirectories", subdirectories);
    ini.set("general", "natural_sort", naturalSort);
    ini.set("general", "autosave_on_select", autosaveOnSelect);
    ini.set("general", "select_next_on_edit", selectNextOnEdit);
    ini.set("general", "show_dir_in_title", showDirInTitle);
    ini.set("general", "grid_lines", gridLines);
    ini.set("messages", "remove_tags", confirmRemoveTags);
    ini.set("messages", "delete_files", confirmDeleteFiles);
    ini.set("messages", "unsaved", confirmUnsaved);
    ini.set("messages", "after_save", showSaveSummary);

    ini.set("tags", "id3v2_version", write.id3v2Version);
    ini.set("tags", "id3v1", write.id3v1 == Id3v1Mode::Write ? "write" : write.id3v1 == Id3v1Mode::Remove ? "remove" : "keep");
    ini.set("tags", "remove_ape_from_mp3", write.removeApeFromMp3);
    ini.set("tags", "keep_file_time", write.keepFileTime);
    ini.set("tags", "cover_filename", coverFilename);
    ini.set("tags", "user_genres", join(userGenres, ";"));
    ini.set("tags", "only_user_genres", onlyUserGenres);

    ini.set("filenames", "windows_safe", rename.windowsSafe);
    ini.set("filenames", "folder_separator_replacement", rename.folderSepReplacement);
    ini.set("filenames", "invalid_replacement", rename.invalidReplacement);

    ini.clearSection("columns");
    ini.set("columns", "count", int(columns.size()));
    for (size_t i = 0; i < columns.size(); i++) {
        const auto& c = columns[i];
        ini.set("columns", "c" + std::to_string(i),
                join({c.name, c.value, c.sortBy, std::to_string(c.width), c.visible ? "1" : "0", c.numeric ? "1" : "0"},
                     "\x1f"));
    }
    ini.clearSection("panel");
    ini.set("panel", "count", int(panelFields.size()));
    ini.set("panel", "version", 2);
    for (size_t i = 0; i < panelFields.size(); i++) {
        const auto& f = panelFields[i];
        ini.set("panel", "f" + std::to_string(i), join({f.label, f.field, f.size, std::to_string(f.rows)}, "\x1f"));
    }
    ini.set("view", "tag_panel", showTagPanel);
    ini.set("view", "cover", showCover);
    ini.set("view", "panel_width", panelWidth);
    ini.set("view", "width", winW);
    ini.set("view", "height", winH);
    ini.set("view", "maximized", winMaximized);
    ini.set("view", "sort_column", sortColumn);
    ini.set("view", "sort_descending", sortDescending);

    ini.set("playlist", "extended", playlistExtended);
    ini.set("playlist", "relative", playlistRelative);
    ini.set("playlist", "utf8", playlistUtf8);
    ini.set("playlist", "name", playlistName);
    {
        char buf[32];
        ini.set("replaygain", "group", int(replayGain.group));
        std::snprintf(buf, sizeof buf, "%g", replayGain.target);
        ini.set("replaygain", "target", buf);
        ini.set("replaygain", "clip", std::string(1, replayGain.clip));
        std::snprintf(buf, sizeof buf, "%g", replayGain.maxPeak);
        ini.set("replaygain", "max_peak", buf);
        ini.set("replaygain", "true_peak", replayGain.truePeak);
        ini.set("replaygain", "skip_existing", replayGain.skipExisting);
        ini.set("replaygain", "lowercase", replayGain.lowercase);
        ini.set("replaygain", "opus_mode", std::string(1, replayGain.opusMode));
    }

    ini.set("tagsources", "musicbrainz_cover_size", mbCoverSize);
    ini.set("tagsources", "discogs_token", discogsToken);
    ini.set("tagsources", "write_cover", tsWriteCover);

    ini.set("export", "template", exportTemplate);
    ini.set("export", "dir", exportDir);

    ini.clearSection("tools");
    for (size_t i = 0; i < tools.size(); i++) ini.set("tools", "t" + std::to_string(i), tools[i]);
    ini.clearSection("history");
    for (const auto& [k, v] : history) ini.set("history", k, join(v, "\x1f"));
}

std::string configDir() {
    std::string d = joinPath(g_get_user_config_dir(), "audio-tagger");
    makeDirs(d);
    return d;
}

std::string settingsPath() { return joinPath(configDir(), "settings.ini"); }

std::string bundledDataDir() {
    if (const char* env = g_getenv("AUDIO_TAGGER_DATADIR")) return env;
    if (isDirectory(std::string(AT_DATADIR) + "/export")) return AT_DATADIR;
    return AT_SOURCE_DATADIR;
}

namespace {

std::string seededDir(const std::string& name) {
    std::string d = joinPath(configDir(), name);
    if (!isDirectory(d)) {
        makeDirs(d);
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string src = joinPath(bundledDataDir(), name);
        for (fs::directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec))
            fs::copy_file(it->path(), fs::path(d) / it->path().filename(), fs::copy_options::skip_existing, ec);
    }
    return d;
}

}  // namespace

std::string actionsDir() { return seededDir("actions"); }
std::string exportDir() { return seededDir("export"); }

bool loadSettings(AppSettings& s) {
    IniFile ini;
    if (!ini.load(settingsPath())) return false;
    s.load(ini);
    return true;
}

bool saveSettings(const AppSettings& s) {
    IniFile ini;
    ini.load(settingsPath());
    s.store(ini);
    return ini.save(settingsPath());
}

}  // namespace at
