// Audio Tagger GUI: shared application state and the entry points of the windows and dialogs.
#pragma once

#include <gtk/gtk.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "filter.hpp"
#include "settings.hpp"
#include "track.hpp"

namespace at {
struct TsRelease;
}

namespace atgui {

extern bool gOffscreen;
// Self test: replace the network calls of the tag sources dialog.
extern std::function<bool(int, const std::string&, const std::string&, std::vector<at::TsRelease>&, std::string&)> gTsSearchOverride;
extern std::function<bool(int, const std::string&, at::TsRelease&, std::string&)> gTsReleaseOverride;
// Runs work() on a thread, then done() on the GTK main loop (synchronously in offscreen mode).
void runAsync(std::function<void()> work, std::function<void()> done);

// One undoable operation: the state of every touched file before and after.
struct UndoItem {
    std::string pathBefore, pathAfter;
    at::Fields fieldsBefore, fieldsAfter;
    std::vector<at::Picture> picsBefore, picsAfter;
};
struct UndoStep {
    std::string name;
    std::vector<UndoItem> items;
};

struct TagPanelField {
    std::string label, field;
    GtkWidget* combo = nullptr;  // GtkComboBoxText with entry (single-line fields)
    GtkWidget* text = nullptr;   // GtkTextView (fields with more than one row)
    std::string initial;         // text shown after the last selection change
    bool dirty = false;
};

struct TagPanel {
    GtkWidget* box = nullptr;      // whole panel (hidden with Ctrl+Q)
    GtkWidget* fieldsBox = nullptr;
    GtkWidget* dirCombo = nullptr; // directory switcher
    std::vector<TagPanelField> fields;
    GtkWidget* coverImage = nullptr;
    GtkWidget* coverLabel = nullptr;
    GtkWidget* coverFrame = nullptr;
    // Cover edits: pending until saved.
    bool coverDirty = false;
    bool coverRemove = false;
    bool hasNewCover = false;
    at::Picture newCover;
    bool updating = false;
    std::vector<int> tracks;  // indices of the files the panel shows
};

struct Options {
    std::vector<std::string> files;
    std::string screenshotDir, selfTestDir;
    bool demo = false;
};

struct App {
    Options opt;
    at::AppSettings settings;
    std::vector<std::unique_ptr<at::Track>> tracks;  // every file in the list
    std::vector<int> view;                           // indices into tracks, in display order
    std::string currentDir;
    std::string filterText;
    at::Filter filter;

    // Widgets
    GtkWidget* window = nullptr;
    GtkAccelGroup* accel = nullptr;
    GtkWidget* paned = nullptr;
    GtkWidget* tree = nullptr;
    GtkListStore* store = nullptr;
    std::vector<int> storeColumns;  // settings.columns index for each visible tree column
    GtkWidget* filterBar = nullptr;
    GtkWidget* filterCombo = nullptr;
    GtkWidget* status = nullptr;
    GtkWidget* statusRight = nullptr;
    GtkWidget* actionsMenu = nullptr;
    GtkWidget* toolsMenu = nullptr;
    GtkWidget* recurseToggle = nullptr;
    GtkWidget* undoItem = nullptr;
    GtkWidget* redoItem = nullptr;
    TagPanel panel;
    std::map<std::string, GtkWidget*> dialogs;  // open dialogs by name (self test, screenshots)

    // State
    std::vector<UndoStep> undo, redo;
    std::vector<std::pair<at::Fields, std::vector<at::Picture>>> clipboard;  // Cut/Copy tags
    bool selectionUpdating = false;
    bool busy = false;
    std::atomic<bool> loadCancel{false};
    std::thread loader;
    int loadGeneration = 0;

    ~App();

    // Selection
    std::vector<at::Track*> selected() const;
    std::vector<int> selectedIndices() const;  // indices into tracks
    std::vector<at::Track*> selectedOrAll() const;
    std::vector<at::Track*> all() const;  // in display order
    void select(const std::vector<int>& trackIndices);
    void selectAll();

    // List
    void rebuildList(bool keepSelection = true);  // after loading, sorting, filtering, column changes
    void refreshTracks(const std::vector<at::Track*>& changed);  // update rows in place
    void refreshAll();
    void sortView();
    void applyFilter();
    void setColumns();

    // Status
    void setStatus(const std::string& msg);
    void updateStatusRight();
    void updateTitle();
    void progress(const std::string& what, size_t done, size_t total);

    // Loading
    void loadDirectory(const std::string& dir, bool append = false);
    void loadPaths(const std::vector<std::string>& paths, bool append);
    void reload();

    // Undo
    UndoStep beginStep(const std::string& name, const std::vector<at::Track*>& tracks) const;
    void commitStep(UndoStep step, const std::vector<at::Track*>& tracks);
    void doUndo();
    void doRedo();
    void updateUndoItems();

    // Tag panel
    void panelFromSelection();
    bool panelDirty() const;
    bool maybeSavePanel();  // asks about unsaved changes; false = cancelled

    // Writing helpers. Writes tags of the tracks (after their fields were changed), records undo.
    int writeTracks(const std::vector<at::Track*>& tracks, const std::string& undoName, const UndoStep* before = nullptr);
    void showErrors(const std::vector<std::string>& errors, const std::string& summary);

    void actionsChanged();  // rebuilds the Actions menu
    void toolsChanged();
};

// Main window parts
GtkWidget* buildFileList(App& app);
GtkWidget* buildTagPanel(App& app);
bool savePanel(App& app);  // writes the tag panel to the files it shows
std::string panelFieldText(const TagPanelField& f);
void rebuildTagPanel(App& app);
void showContextMenu(App& app, GdkEvent* ev);
void fillSortMenu(App& app, GtkWidget* menu);  // View > Sort by (rebuilt each time it opens)

// Operations (operations.cpp)
void doSave(App& app);
void doRemoveTags(App& app);
void doRemoveTagTypes(App& app);
void doCutTags(App& app);
void doCopyTags(App& app);
void doPasteTags(App& app);
void doCopyAsText(App& app);
void doRename(App& app);
void doDeleteFiles(App& app);
void doCopyMoveFiles(App& app, bool move);
void doPlay(App& app);
void doOpenFolder(App& app);
void doPlaylist(App& app, bool selectedOnly);
void doLoadPlaylist(App& app);
void doChangeDir(App& app);
void doAddDir(App& app);
void doFavoriteDir(App& app);
void doRemoveFromList(App& app);
void doInvertSelection(App& app);
void doRunTool(App& app, const std::string& tool);
void doCoverAdd(App& app);
void doCoverExtract(App& app);
void doCoverRemove(App& app);
void doCoverPaste(App& app);
void doCoverCopy(App& app);

// Dialogs
void showTagToFilename(App& app);
void showFilenameToTag(App& app);
void showFilenameToFilename(App& app);
void showTextfileToTag(App& app);
void showTagToTag(App& app);
void showAutoNumbering(App& app);
void showReplayGain(App& app);
void showActions(App& app);
void showQuickAction(App& app);
void runActionGroup(App& app, const std::string& name);
void showExtendedTags(App& app);
void showExport(App& app);
void showPlaylistGenerator(App& app);
void showOptions(App& app, const std::string& page = "");
void showTagSource(App& app, int source);
void showProperties(App& app);
void showShortcuts(App& app);
void showFunctionsHelp(App& app, GtkEntry* target = nullptr);
void showAbout(App& app);
void showFind(App& app);

// A small "insert placeholder" menu button for format string entries.
GtkWidget* formatHelpButton(App& app, GtkWidget* entryOrCombo);

int runSelfTest(App& app);
int runScreenshots(App& app);

}  // namespace atgui
