// Settings shared by the CLI and the GUI, stored in $XDG_CONFIG_HOME/audio-tagger/settings.ini.
// Action groups live in <config>/actions/*.mta, export templates in <config>/export/*.mte.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "convert.hpp"
#include "replaygain.hpp"
#include "track.hpp"

namespace at {

class IniFile {
public:
    bool load(const std::string& path);
    bool save(const std::string& path) const;
    std::string get(const std::string& section, const std::string& key, const std::string& def = "") const;
    int getInt(const std::string& section, const std::string& key, int def) const;
    bool getBool(const std::string& section, const std::string& key, bool def) const;
    bool has(const std::string& section, const std::string& key) const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    void set(const std::string& section, const std::string& key, const char* value) { set(section, key, std::string(value)); }
    void set(const std::string& section, const std::string& key, int value);
    void set(const std::string& section, const std::string& key, bool value);
    void clearSection(const std::string& section);
    std::vector<std::string> keys(const std::string& section) const;

private:
    std::map<std::string, std::map<std::string, std::string>> data_;
};

struct Column {
    std::string name;
    std::string value;   // format string shown
    std::string sortBy;  // format string used for sorting ("" = value)
    int width = 120;
    bool visible = true;
    bool numeric = false;
};
std::vector<Column> defaultColumns();

struct PanelField {
    std::string label;
    std::string field;   // TITLE, ..., or _FILENAME, _COVER
    std::string size = "Full";  // width in the panel: Full, Large, Medium, Small, Tiny (fields share rows)
    int rows = 1;        // > 1: multi-line input
};
const std::vector<std::string>& panelFieldSizes();
int panelFieldSpan(const std::string& size);  // of 12 grid columns
std::vector<PanelField> defaultPanelFields();

enum class StartDir { Empty = 0, Previous = 1, Favorite = 2 };

struct AppSettings {
    // General
    std::string favoriteDir;
    StartDir startDir = StartDir::Previous;
    std::string lastDir;
    bool subdirectories = true;
    bool naturalSort = true;
    bool autosaveOnSelect = false;
    bool selectNextOnEdit = false;
    bool showDirInTitle = true;
    bool gridLines = false;
    bool confirmRemoveTags = true;
    bool confirmDeleteFiles = true;
    bool confirmUnsaved = true;
    bool showSaveSummary = false;
    // Tags
    WriteOptions write;
    std::string coverFilename = "folder";  // export / import name without extension
    std::vector<std::string> userGenres;
    bool onlyUserGenres = false;
    // File names
    RenameOptions rename;
    // View
    std::vector<Column> columns = defaultColumns();
    std::vector<PanelField> panelFields = defaultPanelFields();
    bool showTagPanel = true;
    bool showCover = true;
    int panelWidth = 330;
    int winW = 1280, winH = 800;
    bool winMaximized = false;
    int sortColumn = -1;  // -1 = directory order
    bool sortDescending = false;
    // Playlists
    bool playlistExtended = true;
    bool playlistRelative = true;
    bool playlistUtf8 = true;   // .m3u8

    ReplayGainOptions replayGain;
    std::string playlistName = "%_directory%";
    // Tag sources
    std::string mbCoverSize = "500";  // 250, 500, 1200, full
    std::string discogsToken;
    bool tsWriteCover = true;
    // Export
    std::string exportTemplate = "html_list";
    std::string exportDir;
    // Tools: external programs "Name|command %f"
    std::vector<std::string> tools;
    // Format string histories per dialog ("ttf", "ftt", "ftf_old", "ftf_new", "tff", "ttt", "ttt_field", "filter", ...)
    std::map<std::string, std::vector<std::string>> history;

    void load(const IniFile& ini);
    void store(IniFile& ini) const;
    void remember(const std::string& key, const std::string& value);  // most recent first, max 30
    std::vector<std::string> historyOf(const std::string& key, const std::vector<std::string>& defaults) const;
};

std::string configDir();  // created if missing
std::string settingsPath();
std::string actionsDir();  // <config>/actions (seeded with the bundled groups on first use)
std::string exportDir();   // <config>/export (seeded with the bundled templates on first use)
std::string bundledDataDir();  // installed data dir, or the source tree when running from the build dir
bool loadSettings(AppSettings& s);
bool saveSettings(const AppSettings& s);

const char* appVersion();

}  // namespace at
