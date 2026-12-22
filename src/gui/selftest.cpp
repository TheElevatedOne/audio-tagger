// --self-test DIR: drives the GUI like a user would (menus, dialogs, buttons) on a generated demo
// library in DIR/music, using offscreen windows, and checks the files on disk afterwards.
// --screenshot DIR: renders the main window and the dialogs to DIR/*.png.
// In both modes the settings live in DIR/config and nothing is shown on screen.
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "replaygain.hpp"
#include "app.hpp"
#include "tagsources.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

void pump() {
    for (int i = 0; i < 50 && gtk_events_pending(); i++) gtk_main_iteration_do(FALSE);
}

GtkWidget* findWidget(GtkWidget* w, const std::function<bool(GtkWidget*)>& pred) {
    if (!w) return nullptr;
    if (pred(w)) return w;
    if (GTK_IS_MENU_ITEM(w)) {
        if (GtkWidget* sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(w)))
            if (GtkWidget* r = findWidget(sub, pred)) return r;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList* ch = gtk_container_get_children(GTK_CONTAINER(w));
        GtkWidget* found = nullptr;
        for (GList* c = ch; c && !found; c = c->next) found = findWidget(GTK_WIDGET(c->data), pred);
        g_list_free(ch);
        return found;
    }
    return nullptr;
}

bool click(GtkWidget* root, const std::string& lbl) {
    GtkWidget* b = findWidget(root, [&](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && !GTK_IS_TOGGLE_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) &&
               lbl == gtk_button_get_label(GTK_BUTTON(w));
    });
    if (!b) {
        std::printf("  (button \"%s\" not found)\n", lbl.c_str());
        return false;
    }
    gtk_button_clicked(GTK_BUTTON(b));
    pump();
    return true;
}

bool menu(App& app, const std::string& lbl) {
    GtkWidget* it = findWidget(app.window, [&](GtkWidget* w) {
        return GTK_IS_MENU_ITEM(w) && gtk_menu_item_get_label(GTK_MENU_ITEM(w)) && lbl == gtk_menu_item_get_label(GTK_MENU_ITEM(w));
    });
    if (!it) {
        std::printf("  (menu item \"%s\" not found)\n", lbl.c_str());
        return false;
    }
    gtk_menu_item_activate(GTK_MENU_ITEM(it));
    pump();
    return true;
}

GtkWidget* dialog(App& app, const std::string& id) {
    auto it = app.dialogs.find(id);
    return it == app.dialogs.end() ? nullptr : it->second;
}

// The n-th GtkComboBoxText with an entry inside root.
GtkWidget* nthComboEntry(GtkWidget* root, int n) {
    int k = 0;
    return findWidget(root, [&](GtkWidget* w) { return GTK_IS_COMBO_BOX(w) && gtk_combo_box_get_has_entry(GTK_COMBO_BOX(w)) && k++ == n; });
}

void setCombo(GtkWidget* root, int n, const std::string& text) {
    GtkWidget* c = nthComboEntry(root, n);
    if (c) gtk_entry_set_text(GTK_ENTRY(comboEntryEntry(c)), text.c_str());
    pump();
}

std::vector<int> indicesWhere(App& app, const std::function<bool(const Track&)>& pred) {
    std::vector<int> out;
    for (size_t i = 0; i < app.tracks.size(); i++)
        if (pred(*app.tracks[i])) out.push_back(int(i));
    return out;
}

std::vector<int> byPath(App& app, const std::string& part) {
    return indicesWhere(app, [&](const Track& t) { return t.path.find(part) != std::string::npos; });
}

Track disk(const std::string& path) {
    Track t;
    readTrack(path, t);
    return t;
}

TagPanelField* panelField(App& app, const std::string& field) {
    for (auto& f : app.panel.fields)
        if (f.field == field) return &f;
    return nullptr;
}

TsRelease fakeRelease() {
    TsRelease r;
    r.source = "MusicBrainz";
    r.id = "00000000-0000-0000-0000-000000000001";
    r.title = "Harbour Songs (Remastered)";
    r.artist = "The Paper Boats";
    r.date = "2019-06-01";
    r.country = "XE";
    r.format = "Digital Media";
    r.label = "Self-released";
    r.trackCount = 3;
    for (const char* t : {"Low Tide", "Rope and Anchor", "Lighthouse Keeper"}) {
        TsTrack x;
        x.position = std::to_string(r.tracks.size() + 1);
        x.title = t;
        x.length = 3;
        x.extra.set("MUSICBRAINZ_TRACKID", "rec-" + std::to_string(r.tracks.size() + 1));
        r.tracks.push_back(x);
    }
    r.albumFields.set("MUSICBRAINZ_ALBUMID", r.id);
    r.albumFields.setValues("GENRE", {"Folk"});
    return r;
}

void installFakeSources() {
    gTsSearchOverride = [](int, const std::string&, const std::string&, std::vector<TsRelease>& out, std::string&) {
        TsRelease r = fakeRelease();
        r.tracks.clear();
        out = {r};
        return true;
    };
    gTsReleaseOverride = [](int, const std::string&, TsRelease& r, std::string&) {
        r = fakeRelease();
        return true;
    };
}

}  // namespace

int runSelfTest(App& app) {
    const std::string dir = app.opt.selfTestDir;
    auto& th = testHooks();
    th.active = true;
    th.saveDir = dir;
    installFakeSources();
    int passed = 0, failed = 0;
    auto check = [&](const std::string& name, bool ok) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", name.c_str());
        if (!ok) std::printf("     status: %s\n", gtk_label_get_text(GTK_LABEL(app.status)));
        (ok ? passed : failed)++;
    };
    const std::string music = dir + "/music";
    pump();
    check("demo library is loaded (10 files)", app.tracks.size() == 10 && app.view.size() == 10);
    check("main window has the tag panel fields", panelField(app, "TITLE") && panelField(app, "_FILENAME") && app.panel.coverImage);

    // Filename - Tag on the untagged files
    app.select(byPath(app, "/Unsorted/"));
    check("three unsorted files selected", app.selected().size() == 3);
    menu(app, "_Filename - Tag...");
    GtkWidget* d = dialog(app, "filename-tag");
    check("Filename - Tag dialog opens", d != nullptr);
    setCombo(d, 0, "%artist% - %title%");
    click(d, "_OK");
    check("Filename - Tag wrote ARTIST and TITLE",
          disk(music + "/Unsorted/Copper Kettle - Steam Engine.wav").fields.get("TITLE") == "Steam Engine" &&
              disk(music + "/Unsorted/Glass Garden - Greenhouse Effect.mp3").fields.get("ARTIST") == "Glass Garden");

    // Tag - Filename, undo, redo
    app.select(byPath(app, "/Aurora Fields"));
    menu(app, "_Tag - Filename...");
    d = dialog(app, "tag-filename");
    setCombo(d, 0, "$num(%track%,2). %title%");
    click(d, "_OK");
    std::string renamed = music + "/Northern Lights/Aurora Fields (2021)/03. Magnetic North.mp3";
    check("Tag - Filename renamed the files", fileExists(renamed));
    app.doUndo();
    check("undo restores the old file names", !fileExists(renamed) && fileExists(music + "/Northern Lights/Aurora Fields (2021)/03 - Magnetic North.mp3"));
    app.doRedo();
    check("redo renames them again", fileExists(renamed));

    // Tag panel: edit YEAR for several files, < keep > for differing titles
    auto boats = byPath(app, "/harbour songs/");
    app.select(boats);
    TagPanelField* title = panelField(app, "TITLE");
    TagPanelField* year = panelField(app, "YEAR");
    check("tag panel shows < keep > for differing titles", title && comboEntryText(title->combo) == "< keep >");
    check("tag panel shows the common album", panelField(app, "ALBUM") && comboEntryText(panelField(app, "ALBUM")->combo) == "harbour songs");
    gtk_entry_set_text(GTK_ENTRY(comboEntryEntry(year->combo)), "2020");
    pump();
    check("editing a panel field marks it unsaved", year->dirty && app.panelDirty());
    menu(app, "_Save tag");
    bool allYear = true;
    for (int i : boats) allYear &= disk(app.tracks[size_t(i)]->path).fields.get("YEAR") == "2020";
    check("Save tag writes the panel to all selected files", allYear && !app.panelDirty());

    // Cover from a file through the panel
    th.openQueue = {music + "/The Paper Boats/harbour songs/folder.png"};
    doCoverAdd(app);
    doSave(app);
    bool covers = true;
    for (int i : boats) covers &= disk(app.tracks[size_t(i)]->path).pictures.size() >= 1;
    check("Add cover + Save embeds the cover", covers);

    // Action group
    app.select(boats);
    runActionGroup(app, "Mixed case titles");
    check("action group 'Mixed case titles'", disk(app.tracks[size_t(boats[1])]->path).fields.get("TITLE") == "Rope and Anchor" &&
                                                  disk(app.tracks[size_t(boats[0])]->path).fields.get("ALBUM") == "Harbour Songs");
    // Actions dialog with nothing enabled shows a message
    menu(app, "_Actions...");
    d = dialog(app, "actions");
    check("Actions dialog opens", d != nullptr);
    size_t msgs = th.messages.size();
    click(d, "_OK");
    check("Actions without an enabled group asks to enable one", th.messages.size() == msgs + 1);

    // Quick action: Format value
    app.select(boats);
    showQuickAction(app);
    d = dialog(app, "quick-action");
    check("Actions (Quick) opens", d != nullptr);
    if (d) {
        GtkWidget* type = findWidget(d, [](GtkWidget* w) { return GTK_IS_COMBO_BOX_TEXT(w) && !gtk_combo_box_get_has_entry(GTK_COMBO_BOX(w)); });
        // "Format value" is the third entry of the type list.
        gtk_combo_box_set_active(GTK_COMBO_BOX(type), 2);
        pump();
        // GtkGrid lists its children last-added first: 0 = format string, 1 = field.
        setCombo(d, 1, "COMMENT");
        setCombo(d, 0, "track %_counter% of %_total_files%");
        click(d, "_Run");
    }
    check("quick Format value action", disk(app.tracks[size_t(boats[2])]->path).fields.get("COMMENT") == "track 3 of 3");

    // Auto-numbering
    app.select(boats);
    showAutoNumbering(app);
    click(dialog(app, "autonumber"), "_OK");
    check("auto-numbering writes 01..03", disk(app.tracks[size_t(boats[0])]->path).fields.get("TRACK") == "01" &&
                                              disk(app.tracks[size_t(boats[2])]->path).fields.get("TRACK") == "03");

    // ReplayGain: rsgain does the measuring; without it the menu entry only says what is missing.
    app.select(boats);
    if (at::findRsgain().empty()) {
        size_t before = testHooks().messages.size();
        menu(app, "_ReplayGain...");
        check("ReplayGain without rsgain explains it", testHooks().messages.size() == before + 1 && !dialog(app, "replaygain"));
    } else {
        menu(app, "_ReplayGain...");
        d = dialog(app, "replaygain");
        check("ReplayGain dialog opens", d != nullptr);
        if (d) click(d, "_OK");
        const Track& first = *app.tracks[size_t(boats[0])];
        check("ReplayGain writes track and album gain",
              !disk(first.path).fields.get("REPLAYGAIN_TRACK_GAIN").empty() && !disk(first.path).fields.get("REPLAYGAIN_ALBUM_GAIN").empty());
        check("the list shows the new tags", !first.fields.get("REPLAYGAIN_TRACK_GAIN").empty() && !app.busy);
        check("the other tags are still there", disk(first.path).fields.get("TRACK") == "01");
        menu(app, "_ReplayGain...");
        d = dialog(app, "replaygain");
        // The action combo is the one that starts on "Measure ..."; its second entry removes.
        GtkWidget* action = d ? findWidget(d, [&](GtkWidget* w) {
            if (!GTK_IS_COMBO_BOX_TEXT(w) || gtk_combo_box_get_has_entry(GTK_COMBO_BOX(w))) return false;
            char* t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(w));
            bool is = t && std::string(t).rfind("Measure", 0) == 0;
            g_free(t);
            return is;
        }) : nullptr;
        if (action) gtk_combo_box_set_active(GTK_COMBO_BOX(action), 1);
        pump();
        if (d) click(d, "_OK");
        check("ReplayGain tags can be removed again", action && disk(first.path).fields.get("REPLAYGAIN_TRACK_GAIN").empty() &&
                                                           first.fields.get("REPLAYGAIN_TRACK_GAIN").empty());
    }

    // Tag - Tag
    app.select(boats);
    menu(app, "T_ag - Tag...");
    d = dialog(app, "tag-tag");
    setCombo(d, 0, "ALBUMARTIST");
    setCombo(d, 1, "$caps(%artist%)");
    click(d, "_OK");
    check("Tag - Tag sets ALBUMARTIST", disk(app.tracks[size_t(boats[0])]->path).fields.get("ALBUMARTIST") == "The Paper Boats");

    // Text file - Tag
    auto unsorted = byPath(app, "/Unsorted/");
    app.select(unsorted);
    menu(app, "Te_xt file - Tag...");
    d = dialog(app, "textfile-tag");
    if (d) {
        auto* ta = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(d), "at-text"));
        textAreaSet(ta, "Brass Section (live)\nSteam Engine (live)\nGreenhouse Effect (live)\n");
        setCombo(d, 0, "%title%");
        click(d, "_OK");
    }
    check("Text file - Tag sets one title per line", disk(app.tracks[size_t(unsorted[0])]->path).fields.get("TITLE") == "Brass Section (live)");

    // Filename - Filename
    app.select(unsorted);
    menu(app, "F_ilename - Filename...");
    d = dialog(app, "filename-filename");
    setCombo(d, 0, "%1 - %2");
    setCombo(d, 1, "%2 (%1)");
    click(d, "_OK");
    check("Filename - Filename swaps the parts", fileExists(music + "/Unsorted/Steam Engine (Copper Kettle).wav"));

    // Extended tags: add a field
    app.select({unsorted[0]});
    th.textAnswers = {"MOOD", "calm"};
    showExtendedTags(app);
    d = dialog(app, "extended-tags");
    click(d, "_Add field...");
    click(d, "_OK");
    check("Extended tags adds a field", disk(app.tracks[size_t(unsorted[0])]->path).fields.get("MOOD") == "calm");

    // Copy and paste tags
    app.select({boats[0]});
    doCopyTags(app);
    app.select({unsorted[1]});
    doPasteTags(app);
    check("Copy + Paste tags", disk(app.tracks[size_t(unsorted[1])]->path).fields.get("ALBUM") == "Harbour Songs");
    app.doUndo();
    check("undo of paste", disk(app.tracks[size_t(unsorted[1])]->path).fields.get("ALBUM").empty());

    // Remove tag + undo
    app.select({unsorted[2]});
    doRemoveTags(app);
    check("Remove tag", disk(app.tracks[size_t(unsorted[2])]->path).fields.empty());
    app.doUndo();
    check("undo of Remove tag", !disk(app.tracks[size_t(unsorted[2])]->path).fields.empty());

    // Tag sources (fake network)
    app.select(boats);
    showTagSource(app, 0);
    d = dialog(app, "tag-sources");
    check("Tag Sources searches on open", d != nullptr);
    click(d, "_Next >");
    click(d, "_OK");
    Track b1 = disk(app.tracks[size_t(boats[1])]->path);
    check("Tag Sources writes the release", b1.fields.get("ALBUM") == "Harbour Songs (Remastered)" && b1.fields.get("TRACK") == "2" &&
                                               b1.fields.get("MUSICBRAINZ_TRACKID") == "rec-2" && b1.fields.get("GENRE") == "Folk");

    // Filter and sorting
    app.filterText = "artist HAS kettle";
    app.applyFilter();
    check("filter 'artist HAS kettle' shows 2 files", app.view.size() == 2);
    app.filterText.clear();
    app.applyFilter();
    check("clearing the filter shows all files", app.view.size() == 10);
    app.settings.sortColumn = 3;  // Title
    app.sortView();
    app.rebuildList(false);
    std::string firstTitle = app.tracks[size_t(app.view[0])]->fields.get("TITLE");
    check("sorting by title", firstTitle == "Brass Section (live)");
    app.settings.sortColumn = -1;
    app.rebuildList(false);

    // Export
    showExport(app);
    d = dialog(app, "export");
    if (d) {
        GtkWidget* out = findWidget(d, [](GtkWidget* w) { return GTK_IS_ENTRY(w) && !GTK_IS_SPIN_BUTTON(w); });
        GtkWidget* tv = findWidget(d, [](GtkWidget* w) { return GTK_IS_TREE_VIEW(w); });
        GtkTreeModel* m = gtk_tree_view_get_model(GTK_TREE_VIEW(tv));
        GtkTreeIter it;
        for (bool more = gtk_tree_model_get_iter_first(m, &it); more; more = gtk_tree_model_iter_next(m, &it)) {
            gchar* n = nullptr;
            gtk_tree_model_get(m, &it, 0, &n, -1);
            if (std::string(n) == "html_albums") gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &it);
            g_free(n);
        }
        pump();
        gtk_entry_set_text(GTK_ENTRY(out), (dir + "/albums.html").c_str());
        GtkWidget* selOnly = findWidget(d, [](GtkWidget* w) {
            return GTK_IS_CHECK_BUTTON(w) && std::string(gtk_button_get_label(GTK_BUTTON(w))) == "Only _selected files";
        });
        if (selOnly) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(selOnly), FALSE);
        click(d, "_OK");
    }
    std::string html;
    readFile(dir + "/albums.html", html);
    check("Export with the html_albums template", html.find("Harbour Songs (Remastered)") != std::string::npos &&
                                                      html.find("Magnetic North") != std::string::npos);

    // Playlists
    menu(app, "Playlist (_all files)");
    check("Playlist (all files) is named after the directory", fileExists(dir + "/music.m3u8"));
    showPlaylistGenerator(app);
    d = dialog(app, "playlist-generator");
    setCombo(d, 1, "%album%");  // grid: last added first
    setCombo(d, 0, dir + "/playlists/%album%");
    click(d, "_OK");
    check("Playlist generator", fileExists(dir + "/playlists/Aurora Fields.m3u8"));

    // Options: change the panel and columns, then make sure the window follows.
    showOptions(app, "Columns");
    d = dialog(app, "options");
    check("Options opens", d != nullptr);
    click(d, "_OK");
    check("Options OK keeps the columns", app.settings.columns.size() == defaultColumns().size());

    // Misc windows
    app.select({boats[0]});
    showProperties(app);
    check("Properties", dialog(app, "properties") != nullptr);
    if (dialog(app, "properties")) gtk_widget_destroy(dialog(app, "properties"));
    showFind(app);
    d = dialog(app, "find");
    if (d) {
        setCombo(d, 0, "kettle");
        click(d, "_Find");
        click(d, "Select _files");
        gtk_widget_destroy(d);
    }
    check("Find selects the matching files", app.selected().size() == 2);
    for (auto fn : {showShortcuts, showAbout}) fn(app);
    showFunctionsHelp(app);
    check("help windows open", dialog(app, "shortcuts") && dialog(app, "about") && dialog(app, "functions"));

    // Remove from list
    size_t before = app.tracks.size();
    app.select({0});
    doRemoveFromList(app);
    check("Remove from list", app.tracks.size() == before - 1);
    // Refresh brings it back
    app.reload();
    check("Refresh re-reads the directory", app.tracks.size() == before);

    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

int runScreenshots(App& app) {
    const std::string dir = app.opt.screenshotDir;
    auto& th = testHooks();
    th.active = true;
    th.saveDir = dir;
    installFakeSources();
    int written = 0, bad = 0;
    auto shoot = [&](GtkWidget* w, const std::string& name) {
        pump();
        for (int i = 0; i < 5; i++) {
            pump();
            g_usleep(20000);
        }
        std::string p = dir + "/" + name + ".png";
        cairo_surface_t* s = w ? gtk_offscreen_window_get_surface(GTK_OFFSCREEN_WINDOW(w)) : nullptr;
        if (s && cairo_surface_write_to_png(s, p.c_str()) == CAIRO_STATUS_SUCCESS) {
            written++;
            std::printf("wrote %s\n", p.c_str());
        } else {
            bad++;
            std::printf("FAILED %s\n", p.c_str());
        }
    };
    auto close = [&](const std::string& id) {
        if (GtkWidget* w = dialog(app, id)) gtk_widget_destroy(w);
        pump();
    };
    // Main window with an album selected
    app.select(byPath(app, "/Aurora Fields"));
    shoot(app.window, "main");
    app.select({byPath(app, "/Aurora Fields")[0]});
    gtk_widget_show(app.filterBar);
    gtk_entry_set_text(GTK_ENTRY(comboEntryEntry(app.filterCombo)), "artist PRESENT AND %_bitrate% GREATER 100");
    shoot(app.window, "main-filter");
    gtk_widget_hide(app.filterBar);

    app.select(byPath(app, "/Aurora Fields"));
    showTagToFilename(app);
    setCombo(dialog(app, "tag-filename"), 0, "%albumartist%/%album% (%year%)/$num(%track%,2) %title%");
    shoot(dialog(app, "tag-filename"), "convert-tag-filename");
    close("tag-filename");
    app.select(byPath(app, "/Unsorted/"));
    showFilenameToTag(app);
    shoot(dialog(app, "filename-tag"), "convert-filename-tag");
    close("filename-tag");
    app.select(byPath(app, "/harbour songs/"));
    showActions(app);
    shoot(dialog(app, "actions"), "actions");
    close("actions");
    showQuickAction(app);
    if (GtkWidget* d = dialog(app, "quick-action")) {
        GtkWidget* type = findWidget(d, [](GtkWidget* w) { return GTK_IS_COMBO_BOX_TEXT(w) && !gtk_combo_box_get_has_entry(GTK_COMBO_BOX(w)); });
        gtk_combo_box_set_active(GTK_COMBO_BOX(type), 12);  // Replace with regular expression
        pump();
        shoot(d, "action-editor");
    }
    close("quick-action");
    app.select({byPath(app, "/Aurora Fields")[0]});
    showExtendedTags(app);
    shoot(dialog(app, "extended-tags"), "extended-tags");
    close("extended-tags");
    showExport(app);
    shoot(dialog(app, "export"), "export");
    close("export");
    showOptions(app, "Columns");
    shoot(dialog(app, "options"), "options-columns");
    close("options");
    app.select(byPath(app, "/harbour songs/"));
    showTagSource(app, 0);
    if (GtkWidget* d = dialog(app, "tag-sources")) {
        click(d, "_Next >");
        shoot(d, "tag-sources");
    }
    close("tag-sources");
    showAutoNumbering(app);
    shoot(dialog(app, "autonumber"), "autonumber");
    close("autonumber");
    if (!at::findRsgain().empty()) {
        showReplayGain(app);
        shoot(dialog(app, "replaygain"), "replaygain");
        close("replaygain");
    }
    std::printf("%d screenshots, %d failed\n", written, bad);
    return bad ? 1 : 0;
}

}  // namespace atgui
