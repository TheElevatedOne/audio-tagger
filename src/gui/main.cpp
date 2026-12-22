// audio-tagger: GTK 3 GUI. Main window (menus, tool bar, tag panel, file list, filter bar, status
// bar), loading of directories, undo/redo and the program entry point.
#include <gtk/gtk.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

#include "actions.hpp"
#include "app.hpp"
#include "demo.hpp"
#include "playlist.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

bool gOffscreen = false;

namespace {

struct LoadJob {
    std::atomic<size_t> done{0}, total{0};
    std::atomic<bool> finished{false};
    std::atomic<bool> listing{true};
    std::vector<Track> result;
    bool append = false;
    int generation = 0;
};

std::shared_ptr<LoadJob> gJob;

}  // namespace

App::~App() {
    loadCancel = true;
    if (loader.joinable()) loader.join();
}

// ---------------------------------------------------------------------------------------------
// Selection

std::vector<int> App::selectedIndices() const {
    std::vector<int> out;
    if (!tree) return out;
    GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    GtkTreeModel* model = nullptr;
    GList* rows = gtk_tree_selection_get_selected_rows(sel, &model);
    for (GList* r = rows; r; r = r->next) {
        GtkTreeIter it;
        if (gtk_tree_model_get_iter(model, &it, static_cast<GtkTreePath*>(r->data))) {
            int idx = -1;
            gtk_tree_model_get(model, &it, 0, &idx, -1);
            if (idx >= 0 && idx < int(tracks.size())) out.push_back(idx);
        }
    }
    g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
    return out;
}

std::vector<Track*> App::selected() const {
    std::vector<Track*> out;
    for (int i : selectedIndices()) out.push_back(tracks[size_t(i)].get());
    return out;
}

std::vector<Track*> App::all() const {
    std::vector<Track*> out;
    for (int i : view) out.push_back(tracks[size_t(i)].get());
    return out;
}

std::vector<Track*> App::selectedOrAll() const {
    auto s = selected();
    return s.empty() ? all() : s;
}

void App::select(const std::vector<int>& idx) {
    GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    selectionUpdating = true;
    gtk_tree_selection_unselect_all(sel);
    bool first = true;
    for (size_t row = 0; row < view.size(); row++) {
        if (std::find(idx.begin(), idx.end(), view[row]) == idx.end()) continue;
        GtkTreePath* p = gtk_tree_path_new_from_indices(int(row), -1);
        gtk_tree_selection_select_path(sel, p);
        if (first) {
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(tree), p, nullptr, FALSE);
            gtk_tree_selection_unselect_all(sel);
            for (size_t r2 = 0; r2 < view.size(); r2++)
                if (std::find(idx.begin(), idx.end(), view[r2]) != idx.end()) {
                    GtkTreePath* p2 = gtk_tree_path_new_from_indices(int(r2), -1);
                    gtk_tree_selection_select_path(sel, p2);
                    gtk_tree_path_free(p2);
                }
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(tree), p, nullptr, FALSE, 0, 0);
            first = false;
        }
        gtk_tree_path_free(p);
    }
    selectionUpdating = false;
    panelFromSelection();
    updateStatusRight();
}

void App::selectAll() {
    gtk_tree_selection_select_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)));
}

// ---------------------------------------------------------------------------------------------
// Status

void App::setStatus(const std::string& msg) {
    if (status) gtk_label_set_text(GTK_LABEL(status), msg.c_str());
}

void App::progress(const std::string& what, size_t done, size_t total) {
    setStatus(what + " ... " + std::to_string(done) + " of " + std::to_string(total));
    if (done % 8 == 0 || done == total)
        while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
}

void App::updateStatusRight() {
    if (!statusRight) return;
    auto sel = selectedIndices();
    double len = 0, selLen = 0;
    long long size = 0, selSize = 0;
    for (int i : view) {
        len += tracks[size_t(i)]->info.length;
        size += tracks[size_t(i)]->fileSize;
    }
    for (int i : sel) {
        selLen += tracks[size_t(i)]->info.length;
        selSize += tracks[size_t(i)]->fileSize;
    }
    std::string s;
    if (!sel.empty())
        s = std::to_string(sel.size()) + " (" + fmtDuration(selLen) + " | " + fmtSize(selSize) + ")  /  ";
    s += std::to_string(view.size()) + " (" + fmtDuration(len) + " | " + fmtSize(size) + ")";
    if (view.size() != tracks.size()) s += "  [filtered from " + std::to_string(tracks.size()) + "]";
    gtk_label_set_text(GTK_LABEL(statusRight), s.c_str());
}

void App::updateTitle() {
    if (!window) return;
    std::string t = "Audio Tagger";
    if (settings.showDirInTitle && !currentDir.empty()) t += " - " + currentDir;
    gtk_window_set_title(GTK_WINDOW(window), t.c_str());
}

void App::showErrors(const std::vector<std::string>& errors, const std::string& summary) {
    setStatus(summary);
    if (errors.empty()) {
        if (settings.showSaveSummary && !summary.empty()) infoDialog(GTK_WINDOW(window), summary);
        return;
    }
    std::string msg = summary + "\n\n";
    for (size_t i = 0; i < errors.size() && i < 15; i++) msg += errors[i] + "\n";
    if (errors.size() > 15) msg += "... and " + std::to_string(errors.size() - 15) + " more";
    errorDialog(GTK_WINDOW(window), msg);
}

// ---------------------------------------------------------------------------------------------
// Loading

namespace {

gboolean pollLoad(gpointer d) {
    App& app = *static_cast<App*>(d);
    auto job = gJob;
    if (!job) return G_SOURCE_REMOVE;
    if (!job->finished) {
        if (job->listing)
            app.setStatus("Reading directory ...");
        else
            app.setStatus("Reading tag data ... " + std::to_string(job->done.load()) + " of " + std::to_string(job->total.load()));
        return G_SOURCE_CONTINUE;
    }
    if (app.loader.joinable()) app.loader.join();
    gJob.reset();
    if (job->generation != app.loadGeneration) return G_SOURCE_REMOVE;
    std::vector<int> newIdx;
    if (!job->append) app.tracks.clear();
    // Skip files already in the list when appending.
    std::vector<std::string> existing;
    for (const auto& t : app.tracks) existing.push_back(t->path);
    std::sort(existing.begin(), existing.end());
    int failed = 0;
    for (auto& t : job->result) {
        if (std::binary_search(existing.begin(), existing.end(), t.path)) continue;
        if (!t.readOk) failed++;
        newIdx.push_back(int(app.tracks.size()));
        app.tracks.push_back(std::make_unique<Track>(std::move(t)));
    }
    app.busy = false;
    app.rebuildList(false);
    std::string msg = "Ready";
    if (failed) msg = std::to_string(failed) + " files could not be read";
    app.setStatus(msg);
    if (!app.view.empty() && !job->append) {
        GtkTreePath* p = gtk_tree_path_new_from_indices(0, -1);
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(app.tree), p, nullptr, FALSE);
        gtk_tree_path_free(p);
    }
    app.panelFromSelection();
    return G_SOURCE_REMOVE;
}

}  // namespace

void App::loadPaths(const std::vector<std::string>& paths, bool append) {
    if (!append && !maybeSavePanel()) return;
    loadCancel = true;
    if (loader.joinable()) loader.join();
    loadCancel = false;
    auto job = std::make_shared<LoadJob>();
    job->append = append;
    job->generation = ++loadGeneration;
    gJob = job;
    busy = true;
    bool recurse = settings.subdirectories;
    std::atomic<bool>* cancel = &loadCancel;
    loader = std::thread([job, paths, recurse, cancel] {
        std::vector<std::string> files;
        for (const auto& p : paths) {
            if (cancel->load()) break;
            if (isDirectory(p)) {
                auto l = listAudioFiles(p, recurse);
                files.insert(files.end(), l.begin(), l.end());
            } else if (isSupportedFile(p)) {
                files.push_back(p);
            }
        }
        job->total = files.size();
        job->listing = false;
        job->result = readTracks(files, [job](size_t d, size_t) { job->done = d; }, cancel);
        job->finished = true;
    });
    if (gOffscreen) {
        while (!job->finished) g_usleep(2000);
        pollLoad(this);
    } else {
        g_timeout_add(60, pollLoad, this);
    }
}

void App::loadDirectory(const std::string& dir, bool append) {
    if (dir.empty()) return;
    if (!append) {
        currentDir = dir;
        settings.lastDir = dir;
        settings.remember("dirs", dir);
        if (panel.dirCombo) {
            panel.updating = true;
            comboEntrySet(panel.dirCombo, settings.historyOf("dirs", {}), dir);
            panel.updating = false;
        }
        updateTitle();
    }
    loadPaths({dir}, append);
}

void App::reload() {
    if (!maybeSavePanel()) return;
    std::vector<std::string> paths;
    for (int i : view) paths.push_back(tracks[size_t(i)]->path);
    if (!currentDir.empty() && tracks.size() == view.size() && filterText.empty()) {
        // Plain directory view: read it again (new files appear).
        auto sel = selected();
        std::vector<std::string> selPaths;
        for (auto* t : sel) selPaths.push_back(t->path);
        loadPaths({currentDir}, false);
        std::vector<int> idx;
        for (size_t i = 0; i < tracks.size(); i++)
            if (std::find(selPaths.begin(), selPaths.end(), tracks[i]->path) != selPaths.end()) idx.push_back(int(i));
        if (!idx.empty() && gOffscreen) select(idx);
        return;
    }
    for (auto& t : tracks) {
        Track fresh;
        readTrack(t->path, fresh);
        *t = std::move(fresh);
    }
    refreshAll();
    panelFromSelection();
}

// ---------------------------------------------------------------------------------------------
// Undo

UndoStep App::beginStep(const std::string& name, const std::vector<Track*>& ts) const {
    UndoStep s;
    s.name = name;
    for (auto* t : ts) {
        UndoItem it;
        it.pathBefore = t->path;
        it.fieldsBefore = t->savedFields;
        it.picsBefore = t->savedPictures;
        s.items.push_back(std::move(it));
    }
    return s;
}

void App::commitStep(UndoStep step, const std::vector<Track*>& ts) {
    std::vector<UndoItem> keep;
    for (size_t i = 0; i < step.items.size() && i < ts.size(); i++) {
        UndoItem& it = step.items[i];
        it.pathAfter = ts[i]->path;
        it.fieldsAfter = ts[i]->savedFields;
        it.picsAfter = ts[i]->savedPictures;
        if (it.pathAfter != it.pathBefore || it.fieldsAfter != it.fieldsBefore || !(it.picsAfter == it.picsBefore))
            keep.push_back(std::move(it));
    }
    if (keep.empty()) return;
    step.items = std::move(keep);
    undo.push_back(std::move(step));
    if (undo.size() > 50) undo.erase(undo.begin());
    redo.clear();
    updateUndoItems();
}

namespace {

Track* findTrack(App& app, const std::string& path) {
    for (auto& t : app.tracks)
        if (t->path == path) return t.get();
    return nullptr;
}

// Applies one direction of an undo step. Returns the errors.
std::vector<std::string> applyStep(App& app, const UndoStep& s, bool backwards) {
    std::vector<std::string> errors;
    std::vector<Track*> changed;
    for (const auto& it : s.items) {
        const std::string& from = backwards ? it.pathAfter : it.pathBefore;
        const std::string& to = backwards ? it.pathBefore : it.pathAfter;
        Track* t = findTrack(app, from);
        if (!t) {
            errors.push_back("File \"" + from + "\" is no longer in the list");
            continue;
        }
        const Fields& f = backwards ? it.fieldsBefore : it.fieldsAfter;
        const auto& p = backwards ? it.picsBefore : it.picsAfter;
        if (t->savedFields != f || !(t->savedPictures == p)) {
            t->fields = f;
            t->pictures = p;
            std::string err;
            if (!writeTrack(*t, app.settings.write, err)) errors.push_back(err);
        }
        if (from != to) {
            std::string err;
            if (renameFile(from, to, err))
                t->path = to;
            else
                errors.push_back(err);
        }
        changed.push_back(t);
    }
    app.refreshTracks(changed);
    app.panelFromSelection();
    return errors;
}

}  // namespace

void App::doUndo() {
    if (undo.empty()) return;
    UndoStep s = std::move(undo.back());
    undo.pop_back();
    auto errors = applyStep(*this, s, true);
    redo.push_back(std::move(s));
    showErrors(errors, "Undo: " + redo.back().name);
    updateUndoItems();
}

void App::doRedo() {
    if (redo.empty()) return;
    UndoStep s = std::move(redo.back());
    redo.pop_back();
    auto errors = applyStep(*this, s, false);
    undo.push_back(std::move(s));
    showErrors(errors, "Redo: " + undo.back().name);
    updateUndoItems();
}

void App::updateUndoItems() {
    if (undoItem) {
        gtk_widget_set_sensitive(undoItem, !undo.empty());
        gtk_menu_item_set_label(GTK_MENU_ITEM(undoItem), undo.empty() ? "_Undo" : ("_Undo " + undo.back().name).c_str());
    }
    if (redoItem) {
        gtk_widget_set_sensitive(redoItem, !redo.empty());
        gtk_menu_item_set_label(GTK_MENU_ITEM(redoItem), redo.empty() ? "_Redo" : ("_Redo " + redo.back().name).c_str());
    }
}

int App::writeTracks(const std::vector<Track*>& ts, const std::string& undoName, const UndoStep* before) {
    UndoStep step = before ? *before : beginStep(undoName, ts);
    std::vector<std::string> errors;
    std::vector<Track*> written;
    int n = 0;
    size_t i = 0;
    for (auto* t : ts) {
        i++;
        if (ts.size() > 20) progress("Writing tag data", i, ts.size());
        if (t->fields == t->savedFields && t->pictures == t->savedPictures) {
            t->dirty = false;
            continue;
        }
        std::string err;
        if (writeTrack(*t, settings.write, err)) {
            n++;
        } else {
            errors.push_back(err);
            t->fields = t->savedFields;
            t->pictures = t->savedPictures;
        }
        t->dirty = false;
        written.push_back(t);
    }
    commitStep(std::move(step), ts);
    refreshTracks(ts);
    showErrors(errors, "Saved tag in " + std::to_string(n) + " of " + std::to_string(ts.size()) + " files.");
    return n;
}

// ---------------------------------------------------------------------------------------------
// Menus and tool bar

namespace {

// Ctrl+C/X/V/A go to text entries when one has the focus.
bool forwardToEditable(App& app, const char* signal) {
    GtkWidget* f = gtk_window_get_focus(GTK_WINDOW(app.window));
    if (f && (GTK_IS_ENTRY(f) || GTK_IS_TEXT_VIEW(f))) {
        if (std::strcmp(signal, "select-all") == 0 && GTK_IS_ENTRY(f))
            gtk_editable_select_region(GTK_EDITABLE(f), 0, -1);
        else if (std::strcmp(signal, "select-all") == 0)
            g_signal_emit_by_name(f, "select-all", TRUE);
        else
            g_signal_emit_by_name(f, signal);
        return true;
    }
    return false;
}

GtkWidget* topMenu(GtkWidget* bar, const char* label) {
    GtkWidget* it = gtk_menu_item_new_with_mnemonic(label);
    GtkWidget* m = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), m);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), it);
    return m;
}

GtkWidget* checkItem(GtkWidget* menu, const char* label, bool active, std::function<void(bool)> cb, GtkAccelGroup* acc = nullptr,
                     const char* accel = nullptr) {
    GtkWidget* it = gtk_check_menu_item_new_with_mnemonic(label);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), active);
    auto* fn = new std::function<void(bool)>(std::move(cb));
    g_signal_connect_data(it, "toggled", G_CALLBACK(+[](GtkCheckMenuItem* w, gpointer d) {
                              (*static_cast<std::function<void(bool)>*>(d))(gtk_check_menu_item_get_active(w));
                          }),
                          fn, [](gpointer d, GClosure*) { delete static_cast<std::function<void(bool)>*>(d); }, GConnectFlags(0));
    if (acc && accel) {
        guint key;
        GdkModifierType mods;
        gtk_accelerator_parse(accel, &key, &mods);
        gtk_widget_add_accelerator(it, "activate", acc, key, mods, GTK_ACCEL_VISIBLE);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    return it;
}

GtkWidget* buildMenu(App& app) {
    GtkAccelGroup* acc = app.accel;
    GtkWidget* bar = gtk_menu_bar_new();
    App* a = &app;

    GtkWidget* m = topMenu(bar, "_File");
    menuItem(m, "Change _directory...", [a] { doChangeDir(*a); }, acc, "<Control>d");
    menuItem(m, "_Add directory...", [a] { doAddDir(*a); });
    menuItem(m, "_Favorite directory", [a] { doFavoriteDir(*a); }, acc, "<Control>m");
    menuItem(m, "Load _Playlist/Cuesheet...", [a] { doLoadPlaylist(*a); });
    menuSeparator(m);
    menuItem(m, "_Save tag", [a] { doSave(*a); }, acc, "<Control>s");
    menuItem(m, "_Remove tag", [a] { doRemoveTags(*a); }, acc, "<Control>r");
    menuItem(m, "Remove tag _types...", [a] { doRemoveTagTypes(*a); });
    menuItem(m, "Read _tag", [a] {
        for (auto* t : a->selected()) {
            Track f;
            readTrack(t->path, f);
            *t = std::move(f);
        }
        a->refreshTracks(a->selected());
        a->panelFromSelection();
    }, acc, "<Control>t");
    menuSeparator(m);
    menuItem(m, "Re_name...", [a] { doRename(*a); }, acc, "F2");
    menuItem(m, "_Copy to...", [a] { doCopyMoveFiles(*a, false); });
    menuItem(m, "_Move to...", [a] { doCopyMoveFiles(*a, true); });
    menuItem(m, "D_elete...", [a] { doDeleteFiles(*a); });
    menuSeparator(m);
    menuItem(m, "Playlist (_all files)", [a] { doPlaylist(*a, false); }, acc, "<Control>p");
    menuItem(m, "Playlist (s_elected files)", [a] { doPlaylist(*a, true); });
    menuItem(m, "_Generate Playlists...", [a] { showPlaylistGenerator(*a); }, acc, "<Control><Shift>p");
    menuItem(m, "E_xport...", [a] { showExport(*a); }, acc, "<Control>e");
    menuSeparator(m);
    menuItem(m, "Pl_ay", [a] { doPlay(*a); });
    menuItem(m, "_Open containing folder", [a] { doOpenFolder(*a); });
    menuItem(m, "Propert_ies...", [a] { showProperties(*a); }, acc, "<Alt>Return");
    menuSeparator(m);
    menuItem(m, "E_xit", [a] {
        if (a->maybeSavePanel()) gtk_widget_destroy(a->window);
    }, acc, "<Control>w");

    m = topMenu(bar, "_Edit");
    app.undoItem = menuItem(m, "_Undo", [a] { a->doUndo(); }, acc, "<Control>z");
    app.redoItem = menuItem(m, "_Redo", [a] { a->doRedo(); }, acc, "<Control>y");
    menuSeparator(m);
    menuItem(m, "Cu_t", [a] {
        if (!forwardToEditable(*a, "cut-clipboard")) doCutTags(*a);
    }, acc, "<Control>x");
    menuItem(m, "_Copy", [a] {
        if (!forwardToEditable(*a, "copy-clipboard")) doCopyTags(*a);
    }, acc, "<Control>c");
    menuItem(m, "_Paste", [a] {
        if (!forwardToEditable(*a, "paste-clipboard")) doPasteTags(*a);
    }, acc, "<Control>v");
    menuItem(m, "Copy as te_xt", [a] { doCopyAsText(*a); }, acc, "<Control><Shift>c");
    menuSeparator(m);
    menuItem(m, "Select _all files", [a] {
        if (!forwardToEditable(*a, "select-all")) a->selectAll();
    }, acc, "<Control>a");
    menuItem(m, "U_nselect all", [a] { gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(a->tree))); },
             acc, "<Control>u");
    menuItem(m, "_Invert selection", [a] { doInvertSelection(*a); }, acc, "<Control><Shift>a");
    menuSeparator(m);
    menuItem(m, "_Find...", [a] { showFind(*a); }, acc, "<Control>f");

    m = topMenu(bar, "_Convert");
    menuItem(m, "_Tag - Filename...", [a] { showTagToFilename(*a); }, acc, "<Alt>1");
    menuItem(m, "_Filename - Tag...", [a] { showFilenameToTag(*a); }, acc, "<Alt>2");
    menuItem(m, "F_ilename - Filename...", [a] { showFilenameToFilename(*a); }, acc, "<Alt>3");
    menuItem(m, "Te_xt file - Tag...", [a] { showTextfileToTag(*a); }, acc, "<Alt>4");
    menuItem(m, "T_ag - Tag...", [a] { showTagToTag(*a); }, acc, "<Alt>5");

    app.actionsMenu = topMenu(bar, "_Actions");
    app.actionsChanged();

    m = topMenu(bar, "Tag _Sources");
    menuItem(m, "_MusicBrainz...", [a] { showTagSource(*a, 0); }, acc, "<Control>i");
    menuItem(m, "_Discogs...", [a] { showTagSource(*a, 1); }, acc, "<Control><Shift>i");
    menuSeparator(m);
    menuItem(m, "_Settings...", [a] { showOptions(*a, "Tag Sources"); });

    m = topMenu(bar, "_View");
    menuItem(m, "_Filter", [a] {
        bool vis = gtk_widget_get_visible(a->filterBar);
        gtk_widget_set_visible(a->filterBar, !vis);
        if (!vis) gtk_widget_grab_focus(comboEntryEntry(a->filterCombo));
    }, acc, "F3");
    menuItem(m, "R_efresh", [a] { a->reload(); }, acc, "F5");
    menuSeparator(m);
    checkItem(m, "_Tag panel", app.settings.showTagPanel, [a](bool on) {
        a->settings.showTagPanel = on;
        gtk_widget_set_visible(a->panel.box, on);
    }, acc, "<Control>q");
    checkItem(m, "Show _cover art", app.settings.showCover, [a](bool on) {
        a->settings.showCover = on;
        if (a->panel.coverFrame) gtk_widget_set_visible(a->panel.coverFrame, on);
    });
    checkItem(m, "Include _subdirectories", app.settings.subdirectories, [a](bool on) {
        a->settings.subdirectories = on;
        if (a->recurseToggle) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->recurseToggle), on);
    });
    menuSeparator(m);
    menuItem(m, "E_xtended Tags...", [a] { showExtendedTags(*a); }, acc, "<Alt>t");
    menuItem(m, "C_olumns...", [a] { showOptions(*a, "Columns"); });
    GtkWidget* sortMenu = subMenu(m, "_Sort by");
    GtkWidget* sortItem = gtk_menu_get_attach_widget(GTK_MENU(sortMenu));
    connect(sortItem, "select", [a, sortMenu] { fillSortMenu(*a, sortMenu); });
    fillSortMenu(app, sortMenu);

    app.toolsMenu = topMenu(bar, "T_ools");
    app.toolsChanged();

    m = topMenu(bar, "_Help");
    menuItem(m, "_Keyboard shortcuts", [a] { showShortcuts(*a); }, acc, "F1");
    menuItem(m, "_Scripting functions", [a] { showFunctionsHelp(*a); });
    menuItem(m, "Open _configuration folder", [a] {
        std::string uri = "file://" + configDir();
        g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr);
    });
    menuSeparator(m);
    menuItem(m, "_About Audio Tagger", [a] { showAbout(*a); });
    app.updateUndoItems();
    return bar;
}

GtkWidget* toolButton(const char* icon, const char* text, const std::string& tip, std::function<void()> cb) {
    GtkWidget* b;
    if (icon) {
        b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_LARGE_TOOLBAR);
    } else {
        b = gtk_button_new_with_label(text);
    }
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(b, tip.c_str());
    gtk_widget_set_can_focus(b, FALSE);
    onClicked(b, std::move(cb));
    return b;
}

GtkWidget* buildToolbar(App& app) {
    GtkWidget* bar = hbox(0);
    gtk_style_context_add_class(gtk_widget_get_style_context(bar), "at-toolbar");
    gtk_container_set_border_width(GTK_CONTAINER(bar), 2);
    App* a = &app;
    auto add = [&](GtkWidget* w) { gtk_box_pack_start(GTK_BOX(bar), w, FALSE, FALSE, 0); };
    auto sep = [&] { add(gtk_separator_new(GTK_ORIENTATION_VERTICAL)); };
    add(toolButton("document-open", nullptr, "Change directory (Ctrl+D)", [a] { doChangeDir(*a); }));
    add(toolButton("folder-new", nullptr, "Add directory", [a] { doAddDir(*a); }));
    add(toolButton("user-bookmarks", nullptr, "Favorite directory (Ctrl+M)", [a] { doFavoriteDir(*a); }));
    add(toolButton("view-refresh", nullptr, "Refresh file view (F5)", [a] { a->reload(); }));
    sep();
    add(toolButton("document-save", nullptr, "Save tag (Ctrl+S)", [a] { doSave(*a); }));
    add(toolButton("edit-clear-all", nullptr, "Remove tag (Ctrl+R)", [a] { doRemoveTags(*a); }));
    add(toolButton("edit-undo", nullptr, "Undo (Ctrl+Z)", [a] { a->doUndo(); }));
    add(toolButton("edit-redo", nullptr, "Redo (Ctrl+Y)", [a] { a->doRedo(); }));
    sep();
    add(toolButton(nullptr, "Tag→File", "Tag - Filename (Alt+1)", [a] { showTagToFilename(*a); }));
    add(toolButton(nullptr, "File→Tag", "Filename - Tag (Alt+2)", [a] { showFilenameToTag(*a); }));
    add(toolButton(nullptr, "File→File", "Filename - Filename (Alt+3)", [a] { showFilenameToFilename(*a); }));
    add(toolButton(nullptr, "Text→Tag", "Text file - Tag (Alt+4)", [a] { showTextfileToTag(*a); }));
    add(toolButton(nullptr, "Tag→Tag", "Tag - Tag (Alt+5)", [a] { showTagToTag(*a); }));
    sep();
    add(toolButton("system-run", nullptr, "Actions (Alt+6)", [a] { showActions(*a); }));
    add(toolButton("go-jump", nullptr, "Actions (Quick) (Alt+7)", [a] { showQuickAction(*a); }));
    add(toolButton(nullptr, "1·2·3", "Auto-numbering wizard (Ctrl+K)", [a] { showAutoNumbering(*a); }));
    add(toolButton("document-properties", nullptr, "Extended tags (Alt+T)", [a] { showExtendedTags(*a); }));
    add(toolButton("network-workgroup", nullptr, "Tag sources: MusicBrainz (Ctrl+I)", [a] { showTagSource(*a, 0); }));
    sep();
    add(toolButton("document-send", nullptr, "Export (Ctrl+E)", [a] { showExport(*a); }));
    add(toolButton("view-list", nullptr, "Playlist from all files (Ctrl+P)", [a] { doPlaylist(*a, false); }));
    add(toolButton("edit-find", nullptr, "Filter (F3)", [a] {
        bool vis = gtk_widget_get_visible(a->filterBar);
        gtk_widget_set_visible(a->filterBar, !vis);
        if (!vis) gtk_widget_grab_focus(comboEntryEntry(a->filterCombo));
    }));
    sep();
    add(toolButton("preferences-system", nullptr, "Options (Ctrl+O)", [a] { showOptions(*a); }));
    return bar;
}

GtkWidget* buildFilterBar(App& app) {
    GtkWidget* box = hbox(6);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "at-filterbar");
    gtk_container_set_border_width(GTK_CONTAINER(box), 3);
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new_with_mnemonic("Filte_r:"), FALSE, FALSE, 0);
    app.filterCombo = comboEntry(app.settings.historyOf("filter", {"artist MISSING", "title MISSING", "%_covers% MISSING",
                                                                  "%_bitrate% LESS 192", "%_tag% HAS ID3v1"}),
                                 "");
    gtk_widget_set_tooltip_text(app.filterCombo,
                                "Plain text matches any field. Expressions: FIELD HAS/IS/MATCHES text, FIELD PRESENT/MISSING, "
                                "%field% GREATER/LESS/EQUAL number, combined with AND, OR, NOT and ( ).");
    App* a = &app;
    GtkWidget* e = comboEntryEntry(app.filterCombo);
    gtk_entry_set_placeholder_text(GTK_ENTRY(e), "e.g. artist HAS beatles AND year LESS 1970");
    connect(e, "activate", [a] {
        a->filterText = comboEntryText(a->filterCombo);
        a->settings.remember("filter", a->filterText);
        a->applyFilter();
    });
    // Picking a history entry applies it immediately.
    g_signal_connect(app.filterCombo, "changed", G_CALLBACK(+[](GtkComboBox* c, gpointer d) {
                         if (gtk_combo_box_get_active(c) < 0) return;
                         auto* ap = static_cast<App*>(d);
                         ap->filterText = comboEntryText(ap->filterCombo);
                         ap->applyFilter();
                     }),
                     &app);
    gtk_box_pack_start(GTK_BOX(box), app.filterCombo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), button("_Apply", [a] {
                           a->filterText = comboEntryText(a->filterCombo);
                           a->settings.remember("filter", a->filterText);
                           a->applyFilter();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), button("C_lear", [a] {
                           gtk_entry_set_text(GTK_ENTRY(comboEntryEntry(a->filterCombo)), "");
                           a->filterText.clear();
                           a->applyFilter();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), iconButton("window-close", "Hide the filter (F3)", [a] { gtk_widget_hide(a->filterBar); }),
                       FALSE, FALSE, 0);
    return box;
}

void buildMainWindow(App& app) {
    app.window = gOffscreen ? gtk_offscreen_window_new() : gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(app.window), app.settings.winW, app.settings.winH);
    if (gOffscreen) {
        int w = 1280, h = 800;
        if (const char* sz = g_getenv("AT_SCREENSHOT_SIZE")) std::sscanf(sz, "%dx%d", &w, &h);
        gtk_widget_set_size_request(app.window, w, h);
    } else if (app.settings.winMaximized) {
        gtk_window_maximize(GTK_WINDOW(app.window));
    }
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "audio-tagger");
    app.accel = gtk_accel_group_new();
    gtk_window_add_accel_group(GTK_WINDOW(app.window), app.accel);
    GtkWidget* root = vbox(0);
    gtk_box_pack_start(GTK_BOX(root), buildMenu(app), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), buildToolbar(app), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    app.paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_pack1(GTK_PANED(app.paned), buildTagPanel(app), FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(app.paned), buildFileList(app), TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(app.paned), app.settings.panelWidth);
    gtk_box_pack_start(GTK_BOX(root), app.paned, TRUE, TRUE, 0);
    app.filterBar = buildFilterBar(app);
    gtk_box_pack_start(GTK_BOX(root), app.filterBar, FALSE, FALSE, 0);
    GtkWidget* sb = hbox(8);
    gtk_container_set_border_width(GTK_CONTAINER(sb), 3);
    app.status = label("Ready");
    app.statusRight = label("", true);
    gtk_label_set_ellipsize(GTK_LABEL(app.status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(sb), app.status, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(sb), app.statusRight, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), sb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(app.window), root);

    // Drag and drop of files and folders: replaces the list (Ctrl held: adds).
    static GtkTargetEntry targets[] = {{const_cast<gchar*>("text/uri-list"), 0, 0}};
    gtk_drag_dest_set(app.window, GTK_DEST_DEFAULT_ALL, targets, 1, GdkDragAction(GDK_ACTION_COPY | GDK_ACTION_LINK));
    g_signal_connect(app.window, "drag-data-received",
                     G_CALLBACK(+[](GtkWidget*, GdkDragContext* ctx, gint, gint, GtkSelectionData* data, guint, guint, gpointer d) {
                         auto* a = static_cast<App*>(d);
                         gchar** uris = gtk_selection_data_get_uris(data);
                         std::vector<std::string> paths;
                         for (gchar** u = uris; u && *u; u++) {
                             gchar* path = g_filename_from_uri(*u, nullptr, nullptr);
                             if (path) paths.push_back(path);
                             g_free(path);
                         }
                         g_strfreev(uris);
                         if (paths.empty()) return;
                         GdkModifierType mods;
                         gdk_window_get_device_position(gtk_widget_get_window(a->window),
                                                        gdk_drag_context_get_device(ctx), nullptr, nullptr, &mods);
                         bool add = (mods & GDK_CONTROL_MASK) != 0;
                         if (!add && paths.size() == 1 && isDirectory(paths[0])) {
                             a->loadDirectory(paths[0]);
                         } else {
                             if (!add) {
                                 a->currentDir = dirName(paths[0]);
                                 a->updateTitle();
                             }
                             a->loadPaths(paths, add);
                         }
                     }),
                     &app);
    g_signal_connect(app.window, "delete-event", G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer d) -> gboolean {
                         return static_cast<App*>(d)->maybeSavePanel() ? FALSE : TRUE;
                     }),
                     &app);
    g_signal_connect(app.window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* a = static_cast<App*>(d);
                         if (!gOffscreen) {
                             a->settings.panelWidth = gtk_paned_get_position(GTK_PANED(a->paned));
                         }
                         gtk_main_quit();
                     }),
                     &app);
    g_signal_connect(app.window, "configure-event", G_CALLBACK(+[](GtkWidget* w, GdkEvent*, gpointer d) -> gboolean {
                         auto* a = static_cast<App*>(d);
                         GdkWindow* gw = gtk_widget_get_window(w);
                         bool maxed = gw && (gdk_window_get_state(gw) & GDK_WINDOW_STATE_MAXIMIZED);
                         a->settings.winMaximized = maxed;
                         if (!maxed) gtk_window_get_size(GTK_WINDOW(w), &a->settings.winW, &a->settings.winH);
                         return FALSE;
                     }),
                     &app);
    app.updateTitle();
}

}  // namespace

void App::actionsChanged() {
    if (!actionsMenu) return;
    GList* ch = gtk_container_get_children(GTK_CONTAINER(actionsMenu));
    for (GList* c = ch; c; c = c->next) gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(ch);
    App* a = this;
    menuItem(actionsMenu, "_Actions...", [a] { showActions(*a); }, accel, "<Alt>6");
    menuItem(actionsMenu, "Actions (_Quick)...", [a] { showQuickAction(*a); }, accel, "<Alt>7");
    menuItem(actionsMenu, "Auto-_numbering wizard...", [a] { showAutoNumbering(*a); }, accel, "<Control>k");
    menuSeparator(actionsMenu);
    for (const auto& g : loadActionGroups(actionsDir())) {
        std::string name = g.name;
        GtkWidget* it = gtk_menu_item_new_with_label(name.c_str());
        connect(it, "activate", [a, name] { runActionGroup(*a, name); });
        gtk_menu_shell_append(GTK_MENU_SHELL(actionsMenu), it);
    }
    gtk_widget_show_all(actionsMenu);
}

void App::toolsChanged() {
    if (!toolsMenu) return;
    GList* ch = gtk_container_get_children(GTK_CONTAINER(toolsMenu));
    for (GList* c = ch; c; c = c->next) gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(ch);
    App* a = this;
    menuItem(toolsMenu, "Auto-_numbering wizard...", [a] { showAutoNumbering(*a); });
    menuItem(toolsMenu, "_ReplayGain...", [a] { showReplayGain(*a); }, accel, "<Control>g");
    menuItem(toolsMenu, "_Options...", [a] { showOptions(*a); }, accel, "<Control>o");
    menuSeparator(toolsMenu);
    for (const auto& t : settings.tools) {
        auto p = split(t, "|");
        if (p.size() < 2) continue;
        std::string tool = t;
        GtkWidget* it = gtk_menu_item_new_with_label(p[0].c_str());
        connect(it, "activate", [a, tool] { doRunTool(*a, tool); });
        gtk_menu_shell_append(GTK_MENU_SHELL(toolsMenu), it);
    }
    menuItem(toolsMenu, "_Configure tools...", [a] { showOptions(*a, "Tools"); });
    gtk_widget_show_all(toolsMenu);
}

}  // namespace atgui

int main(int argc, char** argv) {
    using namespace atgui;
    App app;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--screenshot" && i + 1 < argc)
            app.opt.screenshotDir = argv[++i];
        else if (a == "--self-test" && i + 1 < argc)
            app.opt.selfTestDir = argv[++i];
        else if (a == "--demo")
            app.opt.demo = true;
        else if (a == "--version") {
            std::printf("audio-tagger %s\n", AT_VERSION);
            return 0;
        } else if (a == "--help" || a == "-h") {
            std::printf("Usage: audio-tagger [--demo] [--screenshot DIR] [--self-test DIR] [DIR|FILE...]\n"
                        "  DIR|FILE       directory to open or files to list\n"
                        "  --demo         open a generated folder of demo files (in the cache directory)\n"
                        "  --screenshot   render the main window and every dialog to DIR/*.png and exit\n"
                        "  --self-test    click through the GUI on generated files in DIR, check the results\n"
                        "                 and exit (0 = passed, 1 = failed, 77 = no display)\n");
            return 0;
        } else {
            app.opt.files.push_back(a);
        }
    }
    // The demo files, the playlists and the exports all hang off these folders, so a relative path from the
    // command line is made absolute once, here.
    for (std::string* d : {&app.opt.screenshotDir, &app.opt.selfTestDir})
        if (!d->empty()) *d = std::filesystem::absolute(*d).lexically_normal().string();
    gOffscreen = !app.opt.screenshotDir.empty() || !app.opt.selfTestDir.empty();
    if (gOffscreen) {
        // Screenshot and test runs never touch the user's settings.
        std::string dir = !app.opt.selfTestDir.empty() ? app.opt.selfTestDir : app.opt.screenshotDir;
        g_mkdir_with_parents(dir.c_str(), 0755);
        g_setenv("XDG_CONFIG_HOME", (dir + "/config").c_str(), TRUE);
        g_setenv("XDG_CACHE_HOME", (dir + "/cache").c_str(), TRUE);
    }
    if (!gtk_init_check(&argc, &argv)) {
        std::fprintf(stderr, "audio-tagger: cannot open a display\n");
        return gOffscreen ? 77 : 1;
    }
    g_set_prgname("audio-tagger");
    g_set_application_name("Audio Tagger");
    addCss();
    loadSettings(app.settings);
    buildMainWindow(app);
    gtk_widget_show_all(app.window);
    gtk_widget_hide(app.filterBar);
    gtk_widget_set_visible(app.panel.box, app.settings.showTagPanel);
    if (app.panel.coverFrame) gtk_widget_set_visible(app.panel.coverFrame, app.settings.showCover);

    std::string demoDir;
    if (app.opt.demo || gOffscreen) {
        demoDir = gOffscreen ? (app.opt.selfTestDir.empty() ? app.opt.screenshotDir : app.opt.selfTestDir) + "/music"
                             : std::string(g_get_user_cache_dir()) + "/audio-tagger/demo";
        std::string err;
        if (gOffscreen) {
            std::error_code ec;
            std::filesystem::remove_all(demoDir, ec);
        }
        if (!makeDemoLibrary(demoDir, err)) std::fprintf(stderr, "audio-tagger: demo files: %s\n", err.c_str());
    }
    if (!demoDir.empty()) {
        app.loadDirectory(demoDir);
    } else if (!app.opt.files.empty()) {
        if (app.opt.files.size() == 1 && isDirectory(app.opt.files[0])) {
            app.loadDirectory(app.opt.files[0]);
        } else {
            std::vector<std::string> p;
            for (const auto& f : app.opt.files) {
                gchar* abs = g_canonicalize_filename(f.c_str(), nullptr);
                p.push_back(abs);
                g_free(abs);
            }
            app.currentDir = isDirectory(p[0]) ? p[0] : dirName(p[0]);
            app.updateTitle();
            app.loadPaths(p, false);
        }
    } else if (app.settings.startDir == StartDir::Previous && isDirectory(app.settings.lastDir)) {
        app.loadDirectory(app.settings.lastDir);
    } else if (app.settings.startDir == StartDir::Favorite && isDirectory(app.settings.favoriteDir)) {
        app.loadDirectory(app.settings.favoriteDir);
    }
    if (!app.opt.selfTestDir.empty()) return runSelfTest(app);
    if (gOffscreen) return runScreenshots(app);
    gtk_main();
    app.loadCancel = true;
    if (app.loader.joinable()) app.loader.join();
    if (!app.opt.demo) saveSettings(app.settings);
    return 0;
}
