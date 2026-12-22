// Options (Ctrl+O).
#include <algorithm>

#include "app.hpp"
#include "fetch.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

// An editable list of string tuples (columns of the file view, tag panel fields).
struct EditList {
    GtkWidget* widget = nullptr;
    GtkListStore* store = nullptr;
    GtkWidget* tv = nullptr;
    int ncols = 0;
};

void onCellEdited(GtkCellRendererText* r, gchar* path, gchar* text, gpointer d) {
    auto* st = GTK_LIST_STORE(d);
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(r), "at-col"));
    GtkTreeIter it;
    if (gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(st), &it, path)) gtk_list_store_set(st, &it, col, text, -1);
}

void onCellToggled(GtkCellRendererToggle* r, gchar* path, gpointer d) {
    auto* st = GTK_LIST_STORE(d);
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(r), "at-col"));
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(st), &it, path)) return;
    gboolean on;
    gtk_tree_model_get(GTK_TREE_MODEL(st), &it, col, &on, -1);
    gtk_list_store_set(st, &it, col, !on, -1);
}

// kinds: 's' = text, 'b' = check box
EditList makeEditList(const std::vector<std::pair<std::string, char>>& cols, std::function<void(EditList&)> reset) {
    EditList e;
    e.ncols = int(cols.size());
    std::vector<GType> types;
    for (const auto& c : cols) types.push_back(c.second == 'b' ? G_TYPE_BOOLEAN : G_TYPE_STRING);
    e.store = gtk_list_store_newv(gint(types.size()), types.data());
    e.tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(e.store));
    gtk_tree_view_set_reorderable(GTK_TREE_VIEW(e.tv), TRUE);
    for (size_t i = 0; i < cols.size(); i++) {
        GtkCellRenderer* r;
        GtkTreeViewColumn* c;
        if (cols[i].second == 'b') {
            r = gtk_cell_renderer_toggle_new();
            g_signal_connect(r, "toggled", G_CALLBACK(onCellToggled), e.store);
            c = gtk_tree_view_column_new_with_attributes(cols[i].first.c_str(), r, "active", int(i), nullptr);
        } else {
            r = gtk_cell_renderer_text_new();
            g_object_set(r, "editable", TRUE, nullptr);
            g_signal_connect(r, "edited", G_CALLBACK(onCellEdited), e.store);
            c = gtk_tree_view_column_new_with_attributes(cols[i].first.c_str(), r, "text", int(i), nullptr);
            gtk_tree_view_column_set_resizable(c, TRUE);
            gtk_tree_view_column_set_expand(c, i == 1);
        }
        g_object_set_data(G_OBJECT(r), "at-col", GINT_TO_POINTER(int(i)));
        gtk_tree_view_append_column(GTK_TREE_VIEW(e.tv), c);
    }
    GtkWidget* box = vbox(6);
    gtk_box_pack_start(GTK_BOX(box), scrolled(e.tv, 260), TRUE, TRUE, 0);
    GtkWidget* btns = hbox(4);
    GtkListStore* st = e.store;
    GtkWidget* tv = e.tv;
    auto cols2 = cols;
    gtk_box_pack_start(GTK_BOX(btns), button("_Add", [st, tv, cols2] {
                           GtkTreeIter it;
                           gtk_list_store_append(st, &it);
                           for (size_t i = 0; i < cols2.size(); i++) {
                               if (cols2[i].second == 'b')
                                   gtk_list_store_set(st, &it, int(i), TRUE, -1);
                               else
                                   gtk_list_store_set(st, &it, int(i), i == 0 ? "New" : "", -1);
                           }
                           GtkTreePath* p = gtk_tree_model_get_path(GTK_TREE_MODEL(st), &it);
                           gtk_tree_view_set_cursor(GTK_TREE_VIEW(tv), p, gtk_tree_view_get_column(GTK_TREE_VIEW(tv), 0), TRUE);
                           gtk_tree_path_free(p);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btns), button("_Remove", [st, tv] {
                           GtkTreeModel* m;
                           GtkTreeIter it;
                           if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it))
                               gtk_list_store_remove(st, &it);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btns), button("Move _up", [st, tv] {
                           GtkTreeModel* m;
                           GtkTreeIter it;
                           if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return;
                           GtkTreeIter prev = it;
                           if (gtk_tree_model_iter_previous(m, &prev)) gtk_list_store_swap(st, &it, &prev);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btns), button("Move _down", [st, tv] {
                           GtkTreeModel* m;
                           GtkTreeIter it;
                           if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return;
                           GtkTreeIter next = it;
                           if (gtk_tree_model_iter_next(m, &next)) gtk_list_store_swap(st, &it, &next);
                       }),
                       FALSE, FALSE, 0);
    auto* er = new EditList(e);
    gtk_box_pack_end(GTK_BOX(btns), button("R_eset", [er, reset] {
                         gtk_list_store_clear(er->store);
                         reset(*er);
                     }),
                     FALSE, FALSE, 0);
    g_object_set_data_full(G_OBJECT(box), "at-editlist", er, [](gpointer p) { delete static_cast<EditList*>(p); });
    gtk_box_pack_start(GTK_BOX(box), btns, FALSE, FALSE, 0);
    e.widget = box;
    g_object_unref(e.store);
    return e;
}

std::string cellString(GtkTreeModel* m, GtkTreeIter* it, int col) {
    gchar* s = nullptr;
    gtk_tree_model_get(m, it, col, &s, -1);
    std::string r = s ? s : "";
    g_free(s);
    return r;
}

bool cellBool(GtkTreeModel* m, GtkTreeIter* it, int col) {
    gboolean b = FALSE;
    gtk_tree_model_get(m, it, col, &b, -1);
    return b;
}

void fillColumns(EditList& e, const std::vector<Column>& cols) {
    for (const auto& c : cols)
        gtk_list_store_insert_with_values(e.store, nullptr, -1, 0, c.name.c_str(), 1, c.value.c_str(), 2, c.sortBy.c_str(), 3,
                                          std::to_string(c.width).c_str(), 4, c.visible, 5, c.numeric, -1);
}

void fillPanel(EditList& e, const std::vector<PanelField>& f) {
    for (const auto& x : f)
        gtk_list_store_insert_with_values(e.store, nullptr, -1, 0, x.label.c_str(), 1, x.field.c_str(), 2, x.size.c_str(), 3,
                                          std::to_string(x.rows).c_str(), -1);
}

GtkWidget* page(GtkWidget* nb, const char* title) {
    GtkWidget* b = vbox(8, 12);
    GtkWidget* sw = scrolled(b);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), sw, gtk_label_new(title));
    return b;
}

}  // namespace

void showOptions(App& app, const std::string& startPage) {
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), "Options", 860, 580);
    app.dialogs["options"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("options"); });
    const AppSettings& s = app.settings;
    GtkWidget* box = vbox(8, 8);
    GtkWidget* nb = gtk_notebook_new();
    gtk_notebook_set_tab_pos(GTK_NOTEBOOK(nb), GTK_POS_LEFT);
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(nb), TRUE);
    GtkWindow* self = GTK_WINDOW(w);

    // General
    GtkWidget* p = page(nb, "General");
    GtkWidget* g = grid();
    GtkWidget* fav = entry(s.favoriteDir);
    GtkWidget* favRow = hbox(4);
    gtk_box_pack_start(GTK_BOX(favRow), fav, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(favRow), button("_Browse...", [self, fav] {
                           std::string last = entryText(fav);
                           std::string d = chooseFolder(self, "Favorite directory", last);
                           if (!d.empty()) gtk_entry_set_text(GTK_ENTRY(fav), d.c_str());
                       }),
                       FALSE, FALSE, 0);
    gridRow(g, 0, "Favorite directory:", favRow);
    GtkWidget* start = combo({"Empty", "Previous", "Favorite"}, int(s.startDir));
    gridRow(g, 1, "Startup directory:", start);
    gtk_box_pack_start(GTK_BOX(p), frame("Directories", g), FALSE, FALSE, 0);
    GtkWidget* gen = vbox(4);
    GtkWidget* natural = check("Use _natural sorting (Track 2 before Track 10)", s.naturalSort);
    GtkWidget* autosave = check("_Save tags when using arrow keys/single mouse click", s.autosaveOnSelect);
    GtkWidget* nextEdit = check("Automatically select _next file when editing in file view", s.selectNextOnEdit);
    GtkWidget* title = check("Show current _directory in window title", s.showDirInTitle);
    GtkWidget* gridl = check("Display _grid lines at file view", s.gridLines);
    for (auto* c : {natural, autosave, nextEdit, title, gridl}) gtk_box_pack_start(GTK_BOX(gen), c, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(p), frame("General", gen), FALSE, FALSE, 0);
    GtkWidget* msg = vbox(4);
    GtkWidget* mRemove = check("at _removing tags", s.confirmRemoveTags);
    GtkWidget* mDelete = check("at _deleting files", s.confirmDeleteFiles);
    GtkWidget* mUnsaved = check("at _unsaved changes in the tag panel", s.confirmUnsaved);
    GtkWidget* mSaved = check("_after save (summary)", s.showSaveSummary);
    for (auto* c : {mRemove, mDelete, mUnsaved, mSaved}) gtk_box_pack_start(GTK_BOX(msg), c, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(p), frame("Show message", msg), FALSE, FALSE, 0);

    // Tags
    p = page(nb, "Tags");
    g = grid();
    GtkWidget* v2 = comboIds({{"3", "ID3v2.3 (UTF-16)"}, {"4", "ID3v2.4 (UTF-8)"}}, std::to_string(s.write.id3v2Version));
    GtkWidget* v1 = comboIds({{"keep", "Update if present"}, {"write", "Always write"}, {"remove", "Remove"}},
                             s.write.id3v1 == Id3v1Mode::Write ? "write" : s.write.id3v1 == Id3v1Mode::Remove ? "remove" : "keep");
    GtkWidget* ape = check("Remove _APEv2 tags from MP3 files when saving", s.write.removeApeFromMp3);
    GtkWidget* keepTime = check("_Preserve file modification time when saving tags", s.write.keepFileTime);
    gridRow(g, 0, "MP3: write ID3v2 version:", v2);
    gridRow(g, 1, "MP3: ID3v1:", v1);
    gtk_grid_attach(GTK_GRID(g), ape, 0, 2, 3, 1);
    gtk_grid_attach(GTK_GRID(g), keepTime, 0, 3, 3, 1);
    gtk_box_pack_start(GTK_BOX(p), frame("Write", g), FALSE, FALSE, 0);
    GtkWidget* g2 = grid();
    GtkWidget* coverName = entry(s.coverFilename);
    gridRow(g2, 0, "Default file name for cover art:", coverName);
    gtk_box_pack_start(GTK_BOX(p), frame("Cover art", g2), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(p),
                       label("Other formats are written with their native tag: Vorbis comments (FLAC, Ogg, Opus), MP4 atoms "
                             "(M4A), APEv2 (APE, WavPack, Musepack), ASF (WMA), ID3v2 (WAV, AIFF, DSF).",
                             true),
                       FALSE, FALSE, 0);

    // File names
    p = page(nb, "File names");
    g = grid();
    GtkWidget* winSafe = check("Use _Windows-compatible file names (no \\ : * ? \" < > |)", s.rename.windowsSafe);
    GtkWidget* sepRep = entry(s.rename.folderSepReplacement);
    GtkWidget* invRep = entry(s.rename.invalidReplacement);
    gtk_grid_attach(GTK_GRID(g), winSafe, 0, 0, 3, 1);
    gridRow(g, 1, "Replace folder separator in tag values with:", sepRep);
    gridRow(g, 2, "Replace other invalid characters with:", invRep);
    gtk_grid_attach(GTK_GRID(g), label("(empty: remove them; ':' becomes ' -')", true), 1, 3, 2, 1);
    gtk_box_pack_start(GTK_BOX(p), frame("Rename files from tags", g), FALSE, FALSE, 0);

    // Columns
    p = page(nb, "Columns");
    gtk_box_pack_start(GTK_BOX(p), label("Columns of the file view. Value and Sort by are format strings; drag rows to reorder.", true),
                       FALSE, FALSE, 0);
    EditList cols = makeEditList({{"Name", 's'}, {"Value", 's'}, {"Sort by", 's'}, {"Width", 's'}, {"Shown", 'b'}, {"Numeric", 'b'}},
                                 [](EditList& e) { fillColumns(e, defaultColumns()); });
    fillColumns(cols, s.columns);
    gtk_box_pack_start(GTK_BOX(p), cols.widget, TRUE, TRUE, 0);

    // Tag panel
    p = page(nb, "Tag Panel");
    gtk_box_pack_start(GTK_BOX(p), label("Fields of the tag panel. _FILENAME renames the file, _COVER shows the cover art.\n"
                                         "Size: Full, Large (3/4), Medium (1/2), Small (1/3) or Tiny (1/4) of the panel width; "
                                         "fields that fit share a row. Rows > 1 gives a multi-line field.",
                                         true),
                       FALSE, FALSE, 0);
    EditList pan = makeEditList({{"Label", 's'}, {"Field", 's'}, {"Size", 's'}, {"Rows", 's'}},
                                [](EditList& e) { fillPanel(e, defaultPanelFields()); });
    fillPanel(pan, s.panelFields);
    gtk_box_pack_start(GTK_BOX(p), pan.widget, TRUE, TRUE, 0);

    // Genres
    p = page(nb, "Genres");
    gtk_box_pack_start(GTK_BOX(p), label("User-defined genres (one per line), listed first in the tag panel:"), FALSE, FALSE, 0);
    GtkWidget* genres = textArea(join(s.userGenres, "\n"));
    gtk_box_pack_start(GTK_BOX(p), scrolled(genres, 260), TRUE, TRUE, 0);
    GtkWidget* onlyUser = check("Show _only user-defined genres", s.onlyUserGenres);
    gtk_box_pack_start(GTK_BOX(p), onlyUser, FALSE, FALSE, 0);

    // Playlist
    p = page(nb, "Playlist");
    g = grid();
    GtkWidget* plExt = check("Write _extended info (#EXTINF)", s.playlistExtended);
    GtkWidget* plRel = check("Entries _relative to the playlist", s.playlistRelative);
    GtkWidget* plUtf = check("Unicode playlists (._m3u8)", s.playlistUtf8);
    GtkWidget* plName = entry(s.playlistName);
    gtk_grid_attach(GTK_GRID(g), plExt, 0, 0, 3, 1);
    gtk_grid_attach(GTK_GRID(g), plRel, 0, 1, 3, 1);
    gtk_grid_attach(GTK_GRID(g), plUtf, 0, 2, 3, 1);
    gridRow(g, 3, "Filename of playlist (format string):", plName);
    gtk_box_pack_start(GTK_BOX(p), frame("Playlist", g), FALSE, FALSE, 0);

    // Tag sources
    p = page(nb, "Tag Sources");
    g = grid();
    GtkWidget* mbSize = comboIds({{"250", "250 px"}, {"500", "500 px"}, {"1200", "1200 px"}, {"full", "Original size"}}, s.mbCoverSize);
    GtkWidget* token = entry(s.discogsToken);
    gtk_entry_set_visibility(GTK_ENTRY(token), FALSE);
    GtkWidget* wcover = check("Download and save the _cover", s.tsWriteCover);
    gridRow(g, 0, "MusicBrainz cover size:", mbSize);
    gridRow(g, 1, "Discogs personal access token:", token);
    gtk_grid_attach(GTK_GRID(g), wcover, 0, 2, 3, 1);
    GtkWidget* link = gtk_link_button_new_with_label("https://www.discogs.com/settings/developers", "Create a Discogs token");
    gtk_widget_set_halign(link, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(g), link, 1, 3, 2, 1);
    gtk_box_pack_start(GTK_BOX(p), frame("Tag Sources", g), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(p),
                       label(httpAvailable() ? "MusicBrainz needs no account (at most one request per second). Discogs search "
                                               "needs a token; a Discogs release URL or number works without one."
                                             : "This build has no network support (built without libcurl).",
                             true),
                       FALSE, FALSE, 0);

    // Tools
    p = page(nb, "Tools");
    gtk_box_pack_start(GTK_BOX(p), label("External programs for the Tools menu, one per line: Name|command\n"
                                         "%f = each selected file (one run per file), %F = all selected files, %d = directory. "
                                         "Without a placeholder all files are appended.\n"
                                         "Example: Edit in Audacity|audacity %f   or   Play in mpv|mpv %F",
                                         true),
                       FALSE, FALSE, 0);
    GtkWidget* tools = textArea(join(s.tools, "\n"), true);
    gtk_box_pack_start(GTK_BOX(p), scrolled(tools, 220), TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(box), nb, TRUE, TRUE, 0);
    // Open the requested page.
    for (int i = 0; i < gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb)); i++) {
        GtkWidget* pg = gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), i);
        const char* t = gtk_notebook_get_tab_label_text(GTK_NOTEBOOK(nb), pg);
        if (t && startPage == t) gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), i);
    }
    g_object_set_data(G_OBJECT(w), "at-notebook", nb);

    GtkListStore* colStore = cols.store;
    GtkListStore* panStore = pan.store;
    GtkWidget* ok = button("_OK", [=] {
        AppSettings& o = a->settings;
        o.favoriteDir = trim(entryText(fav));
        o.startDir = StartDir(std::max(0, comboIndex(start)));
        o.naturalSort = checked(natural);
        o.autosaveOnSelect = checked(autosave);
        o.selectNextOnEdit = checked(nextEdit);
        o.showDirInTitle = checked(title);
        o.gridLines = checked(gridl);
        o.confirmRemoveTags = checked(mRemove);
        o.confirmDeleteFiles = checked(mDelete);
        o.confirmUnsaved = checked(mUnsaved);
        o.showSaveSummary = checked(mSaved);
        o.write.id3v2Version = comboId(v2) == "4" ? 4 : 3;
        std::string m1 = comboId(v1);
        o.write.id3v1 = m1 == "write" ? Id3v1Mode::Write : m1 == "remove" ? Id3v1Mode::Remove : Id3v1Mode::Keep;
        o.write.removeApeFromMp3 = checked(ape);
        o.write.keepFileTime = checked(keepTime);
        o.coverFilename = trim(entryText(coverName)).empty() ? "folder" : trim(entryText(coverName));
        o.rename.windowsSafe = checked(winSafe);
        o.rename.folderSepReplacement = entryText(sepRep);
        o.rename.invalidReplacement = entryText(invRep);
        // Columns
        std::vector<Column> nc;
        GtkTreeModel* m = GTK_TREE_MODEL(colStore);
        GtkTreeIter it;
        for (bool more = gtk_tree_model_get_iter_first(m, &it); more; more = gtk_tree_model_iter_next(m, &it)) {
            Column c;
            c.name = cellString(m, &it, 0);
            c.value = cellString(m, &it, 1);
            c.sortBy = cellString(m, &it, 2);
            c.width = std::max(30, int(leadingInt(cellString(m, &it, 3), 120)));
            c.visible = cellBool(m, &it, 4);
            c.numeric = cellBool(m, &it, 5);
            if (!c.name.empty() && !c.value.empty()) nc.push_back(c);
        }
        if (nc.empty()) nc = defaultColumns();
        bool colsChanged = nc.size() != o.columns.size();
        for (size_t i = 0; !colsChanged && i < nc.size(); i++)
            colsChanged = nc[i].name != o.columns[i].name || nc[i].value != o.columns[i].value || nc[i].sortBy != o.columns[i].sortBy ||
                          nc[i].width != o.columns[i].width || nc[i].visible != o.columns[i].visible || nc[i].numeric != o.columns[i].numeric;
        if (colsChanged && size_t(o.sortColumn + 1) > nc.size()) o.sortColumn = -1;
        o.columns = nc;
        // Tag panel
        std::vector<PanelField> np;
        m = GTK_TREE_MODEL(panStore);
        for (bool more = gtk_tree_model_get_iter_first(m, &it); more; more = gtk_tree_model_iter_next(m, &it)) {
            PanelField f{cellString(m, &it, 0), asciiUpper(trim(cellString(m, &it, 1))), "Full", 1};
            std::string sz = capsMixed(trim(cellString(m, &it, 2)));
            for (const auto& known : panelFieldSizes())
                if (known == sz) f.size = sz;
            f.rows = std::max(1, std::min(20, int(leadingInt(cellString(m, &it, 3), 1))));
            if (!f.field.empty()) np.push_back(f);
        }
        bool panelChanged = np.size() != o.panelFields.size();
        for (size_t i = 0; !panelChanged && i < np.size(); i++)
            panelChanged = np[i].label != o.panelFields[i].label || np[i].field != o.panelFields[i].field ||
                           np[i].size != o.panelFields[i].size || np[i].rows != o.panelFields[i].rows;
        o.panelFields = np;
        o.userGenres.clear();
        for (const auto& l : split(textAreaText(genres), "\n"))
            if (!trim(l).empty()) o.userGenres.push_back(trim(l));
        o.onlyUserGenres = checked(onlyUser);
        o.playlistExtended = checked(plExt);
        o.playlistRelative = checked(plRel);
        o.playlistUtf8 = checked(plUtf);
        o.playlistName = entryText(plName);
        o.mbCoverSize = comboId(mbSize);
        o.discogsToken = trim(entryText(token));
        o.tsWriteCover = checked(wcover);
        o.tools.clear();
        for (const auto& l : split(textAreaText(tools), "\n"))
            if (l.find('|') != std::string::npos) o.tools.push_back(trim(l));
        gtk_widget_destroy(w);
        if (colsChanged) a->setColumns();
        a->rebuildList(true);
        if (panelChanged) rebuildTagPanel(*a);
        a->toolsChanged();
        a->updateTitle();
        if (!gOffscreen) saveSettings(a->settings);
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

}  // namespace atgui
