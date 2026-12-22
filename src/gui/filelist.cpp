// The file view: one row per file, columns from format strings (Options > Columns), sortable by
// clicking the header, editable in place for columns that show a single field.
#include <algorithm>

#include "actions.hpp"
#include "app.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

constexpr int kColIndex = 0;
constexpr int kColWeight = 1;
constexpr int kColFirst = 2;

std::string cellText(const App& app, const Track& t, const Column& c, int row) {
    ScriptEnv env;
    env.track = &t;
    env.counter = row + 1;
    env.total = int(app.view.size());
    env.workingDir = app.currentDir;
    std::string s = evalScript(c.value, env);
    // One line per cell.
    if (s.find('\n') != std::string::npos) s = replaceAll(replaceAll(s, "\r", ""), "\n", " ¶ ");
    if (s.size() > 400) s = u8substr(s, 0, 400) + "…";
    return s;
}

void fillRow(App& app, GtkTreeIter* it, int idx, int row) {
    const Track& t = *app.tracks[size_t(idx)];
    gtk_list_store_set(app.store, it, kColIndex, idx, kColWeight, t.dirty ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL, -1);
    for (size_t c = 0; c < app.settings.columns.size(); c++) {
        if (!app.settings.columns[c].visible) continue;
        std::string s = t.readOk ? cellText(app, t, app.settings.columns[c], row) : (c == 0 ? baseName(t.path) : "");
        gtk_list_store_set(app.store, it, kColFirst + int(c), s.c_str(), -1);
    }
}

void onEdited(GtkCellRendererText* r, gchar* pathStr, gchar* text, gpointer d) {
    App& app = *static_cast<App*>(d);
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(r), "at-column"));
    if (col < 0 || size_t(col) >= app.settings.columns.size()) return;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(app.store), &it, pathStr)) return;
    int idx = -1;
    gtk_tree_model_get(GTK_TREE_MODEL(app.store), &it, kColIndex, &idx, -1);
    if (idx < 0) return;
    Track* t = app.tracks[size_t(idx)].get();
    std::string field;
    Script sc(app.settings.columns[size_t(col)].value);
    std::string value = text;
    if (sc.isPlainField(field)) {
        if (t->fields.get(field) == value) return;
        t->fields.set(field, value);
        app.writeTracks({t}, "Change tag");
    } else if (sc.source() == "%_filename%" || sc.source() == "%_filename_ext%") {
        std::string ext = extension(t->path);
        std::string name = sanitizeFilenamePart(value, app.settings.rename.windowsSafe, app.settings.rename.invalidReplacement);
        if (sc.source() == "%_filename%" && !ext.empty()) name += "." + ext;
        std::string to = joinPath(dirName(t->path), name);
        if (to == t->path || trim(value).empty()) return;
        UndoStep step = app.beginStep("Rename", {t});
        std::string err;
        if (renameFile(t->path, to, err)) {
            t->path = to;
            app.commitStep(std::move(step), {t});
            app.refreshTracks({t});
        } else {
            errorDialog(GTK_WINDOW(app.window), err);
        }
    }
    if (app.settings.selectNextOnEdit) {
        GtkTreePath* p = gtk_tree_path_new_from_string(pathStr);
        gtk_tree_path_next(p);
        GtkTreeIter n;
        if (gtk_tree_model_get_iter(GTK_TREE_MODEL(app.store), &n, p))
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(app.tree), p, nullptr, FALSE);
        gtk_tree_path_free(p);
    }
}

void onHeaderClicked(GtkTreeViewColumn* tc, gpointer d) {
    App& app = *static_cast<App*>(d);
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tc), "at-column"));
    if (app.settings.sortColumn == col)
        app.settings.sortDescending = !app.settings.sortDescending;
    else {
        app.settings.sortColumn = col;
        app.settings.sortDescending = false;
    }
    app.sortView();
    app.rebuildList(true);
}

void onColumnWidth(GObject* obj, GParamSpec*, gpointer d) {
    App& app = *static_cast<App*>(d);
    int col = GPOINTER_TO_INT(g_object_get_data(obj, "at-column"));
    if (col >= 0 && size_t(col) < app.settings.columns.size()) {
        int w = gtk_tree_view_column_get_width(GTK_TREE_VIEW_COLUMN(obj));
        if (w > 10) app.settings.columns[size_t(col)].width = w;
    }
}

void setSort(App& app, int col, bool desc) {
    app.settings.sortColumn = col;
    app.settings.sortDescending = desc;
    app.sortView();
    app.rebuildList(true);
}

// Width that fits the header and the longest text of the column (measured with the list's font).
int fitWidth(App& app, int col) {
    if (col < 0 || size_t(col) >= app.settings.columns.size()) return 100;
    PangoLayout* l = gtk_widget_create_pango_layout(app.tree, app.settings.columns[size_t(col)].name.c_str());
    int w = 0, h = 0, best = 0;
    pango_layout_get_pixel_size(l, &w, &h);
    best = w + 28;  // room for the sort arrow
    GtkTreeModel* m = GTK_TREE_MODEL(app.store);
    GtkTreeIter it;
    int n = 0;
    for (bool more = gtk_tree_model_get_iter_first(m, &it); more && n < 3000; more = gtk_tree_model_iter_next(m, &it), n++) {
        gchar* t = nullptr;
        gtk_tree_model_get(m, &it, kColFirst + col, &t, -1);
        if (t) {
            pango_layout_set_text(l, t, -1);
            pango_layout_get_pixel_size(l, &w, &h);
            best = std::max(best, w + 16);
            g_free(t);
        }
    }
    g_object_unref(l);
    return std::min(best, 900);
}

void autosize(App& app, int only) {
    for (int c : app.storeColumns)
        if (only < 0 || c == only) app.settings.columns[size_t(c)].width = fitWidth(app, c);
    app.setColumns();
    app.rebuildList(true);
}

void headerMenu(App& app, GdkEvent* ev, int col) {
    GtkWidget* m = gtk_menu_new();
    App* a = &app;
    if (col >= 0 && size_t(col) < app.settings.columns.size()) {
        const std::string& n = app.settings.columns[size_t(col)].name;
        menuItem(m, "Sort by " + n + " (_ascending)", [a, col] { setSort(*a, col, false); });
        menuItem(m, "Sort by " + n + " (_descending)", [a, col] { setSort(*a, col, true); });
        menuItem(m, "Directory _order (no sorting)", [a] { setSort(*a, -1, false); });
        menuSeparator(m);
        menuItem(m, "Auto-size _this column", [a, col] { autosize(*a, col); });
    }
    menuItem(m, "Auto-size all _columns", [a] { autosize(*a, -1); });
    menuSeparator(m);
    for (size_t i = 0; i < app.settings.columns.size(); i++) {
        GtkWidget* it = gtk_check_menu_item_new_with_label(app.settings.columns[i].name.c_str());
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), app.settings.columns[i].visible);
        connect(it, "activate", [a, i] {
            a->settings.columns[i].visible = !a->settings.columns[i].visible;
            a->setColumns();
            a->rebuildList(true);
        });
        gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
    }
    menuSeparator(m);
    menuItem(m, "Customize columns...", [a] { showOptions(*a, "Columns"); });
    gtk_widget_show_all(m);
    gtk_menu_popup_at_pointer(GTK_MENU(m), ev);
}

gboolean onHeaderButton(GtkWidget* btn, GdkEventButton* ev, gpointer d) {
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3) return FALSE;
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "at-column"));
    headerMenu(*static_cast<App*>(d), reinterpret_cast<GdkEvent*>(ev), col);
    return TRUE;
}

gboolean onButton(GtkWidget* w, GdkEventButton* ev, gpointer d) {
    App& app = *static_cast<App*>(d);
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3) return FALSE;
    // Right click on the header row?
    GdkWindow* bin = gtk_tree_view_get_bin_window(GTK_TREE_VIEW(w));
    if (ev->window != bin) {
        headerMenu(app, reinterpret_cast<GdkEvent*>(ev), -1);
        return TRUE;
    }
    GtkTreePath* p = nullptr;
    if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), int(ev->x), int(ev->y), &p, nullptr, nullptr, nullptr)) {
        GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(w));
        if (!gtk_tree_selection_path_is_selected(sel, p)) {
            gtk_tree_selection_unselect_all(sel);
            gtk_tree_selection_select_path(sel, p);
        }
        gtk_tree_path_free(p);
    }
    showContextMenu(app, reinterpret_cast<GdkEvent*>(ev));
    return TRUE;
}

gboolean onKey(GtkWidget*, GdkEventKey* ev, gpointer d) {
    App& app = *static_cast<App*>(d);
    if (ev->keyval == GDK_KEY_Delete && !(ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK))) {
        if (ev->state & GDK_SHIFT_MASK)
            doDeleteFiles(app);
        else
            doRemoveFromList(app);
        return TRUE;
    }
    if (ev->keyval == GDK_KEY_Menu) {
        showContextMenu(app, reinterpret_cast<GdkEvent*>(ev));
        return TRUE;
    }
    return FALSE;
}

}  // namespace

void App::setColumns() {
    // Remove old tree view columns.
    GList* cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(tree));
    for (GList* c = cols; c; c = c->next) gtk_tree_view_remove_column(GTK_TREE_VIEW(tree), GTK_TREE_VIEW_COLUMN(c->data));
    g_list_free(cols);
    size_t n = settings.columns.size();
    std::vector<GType> types(size_t(kColFirst) + n, G_TYPE_STRING);
    types[kColIndex] = G_TYPE_INT;
    types[kColWeight] = G_TYPE_INT;
    GtkListStore* st = gtk_list_store_newv(gint(types.size()), types.data());
    gtk_tree_view_set_model(GTK_TREE_VIEW(tree), GTK_TREE_MODEL(st));
    if (store) g_object_unref(store);
    store = st;
    storeColumns.clear();
    for (size_t i = 0; i < n; i++) {
        const Column& c = settings.columns[i];
        if (!c.visible) continue;
        GtkCellRenderer* r = gtk_cell_renderer_text_new();
        std::string f;
        Script sc(c.value);
        bool editable = sc.isPlainField(f) || c.value == "%_filename%" || c.value == "%_filename_ext%";
        g_object_set(r, "editable", editable, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
        if (c.numeric) g_object_set(r, "xalign", 1.0, nullptr);
        g_object_set_data(G_OBJECT(r), "at-column", GINT_TO_POINTER(int(i)));
        g_signal_connect(r, "edited", G_CALLBACK(onEdited), this);
        GtkTreeViewColumn* tc =
            gtk_tree_view_column_new_with_attributes(c.name.c_str(), r, "text", kColFirst + int(i), "weight", kColWeight, nullptr);
        gtk_tree_view_column_set_resizable(tc, TRUE);
        gtk_tree_view_column_set_sizing(tc, GTK_TREE_VIEW_COLUMN_FIXED);
        gtk_tree_view_column_set_fixed_width(tc, std::max(30, c.width));
        gtk_tree_view_column_set_clickable(tc, TRUE);
        gtk_tree_view_column_set_reorderable(tc, FALSE);
        g_object_set_data(G_OBJECT(tc), "at-column", GINT_TO_POINTER(int(i)));
        if (settings.sortColumn == int(i)) {
            gtk_tree_view_column_set_sort_indicator(tc, TRUE);
            gtk_tree_view_column_set_sort_order(tc, settings.sortDescending ? GTK_SORT_DESCENDING : GTK_SORT_ASCENDING);
        }
        g_signal_connect(tc, "clicked", G_CALLBACK(onHeaderClicked), this);
        if (GtkWidget* btn = gtk_tree_view_column_get_button(tc)) {
            g_object_set_data(G_OBJECT(btn), "at-column", GINT_TO_POINTER(int(i)));
            gtk_widget_set_tooltip_text(btn, (c.name + ": click to sort, drag the edge to resize, right click for more").c_str());
            g_signal_connect(btn, "button-press-event", G_CALLBACK(onHeaderButton), this);
        }
        g_signal_connect(tc, "notify::width", G_CALLBACK(onColumnWidth), this);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), tc);
        storeColumns.push_back(int(i));
    }
    gtk_tree_view_set_grid_lines(GTK_TREE_VIEW(tree), settings.gridLines ? GTK_TREE_VIEW_GRID_LINES_BOTH : GTK_TREE_VIEW_GRID_LINES_NONE);
}

void App::sortView() {
    int col = settings.sortColumn;
    auto byPath = [&](int a, int b) {
        const std::string& pa = tracks[size_t(a)]->path;
        const std::string& pb = tracks[size_t(b)]->path;
        std::string da = dirName(pa), db = dirName(pb);
        if (da != db) return settings.naturalSort ? naturalCompare(da, db) < 0 : da < db;
        return settings.naturalSort ? naturalCompare(baseName(pa), baseName(pb)) < 0 : baseName(pa) < baseName(pb);
    };
    if (col < 0 || size_t(col) >= settings.columns.size()) {
        std::stable_sort(view.begin(), view.end(), byPath);
        return;
    }
    const Column& c = settings.columns[size_t(col)];
    std::string expr = c.sortBy.empty() ? c.value : c.sortBy;
    std::vector<std::pair<std::string, int>> keys;
    for (int i : view) {
        ScriptEnv env;
        env.track = tracks[size_t(i)].get();
        keys.push_back({evalScript(expr, env), i});
    }
    bool desc = settings.sortDescending;
    bool natural = settings.naturalSort || c.numeric;
    std::stable_sort(keys.begin(), keys.end(), [&](const auto& x, const auto& y) {
        int r = natural ? naturalCompare(x.first, y.first) : (x.first < y.first ? -1 : x.first == y.first ? 0 : 1);
        if (r == 0) return byPath(x.second, y.second);
        return desc ? r > 0 : r < 0;
    });
    for (size_t k = 0; k < keys.size(); k++) view[k] = keys[k].second;
}

void App::applyFilter() {
    filter = Filter(filterText);
    if (!filter.valid()) {
        setStatus("Filter: " + filter.error());
        return;
    }
    rebuildList(true);
    setStatus(filterText.empty() ? "Ready" : "Filter: " + std::to_string(view.size()) + " of " + std::to_string(tracks.size()) + " files");
}

void App::rebuildList(bool keepSelection) {
    std::vector<int> sel = keepSelection ? selectedIndices() : std::vector<int>();
    view.clear();
    for (size_t i = 0; i < tracks.size(); i++)
        if (filter.empty() || filter.matches(*tracks[i])) view.push_back(int(i));
    sortView();
    selectionUpdating = true;
    // Detach the model while filling (much faster for large lists).
    g_object_ref(store);
    gtk_tree_view_set_model(GTK_TREE_VIEW(tree), nullptr);
    gtk_list_store_clear(store);
    for (size_t row = 0; row < view.size(); row++) {
        GtkTreeIter it;
        gtk_list_store_insert_with_values(store, &it, -1, -1);
        fillRow(*this, &it, view[row], int(row));
    }
    gtk_tree_view_set_model(GTK_TREE_VIEW(tree), GTK_TREE_MODEL(store));
    g_object_unref(store);
    // Sort indicators
    GList* cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(tree));
    for (GList* c = cols; c; c = c->next) {
        auto* tc = GTK_TREE_VIEW_COLUMN(c->data);
        int ci = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tc), "at-column"));
        gtk_tree_view_column_set_sort_indicator(tc, ci == settings.sortColumn);
        gtk_tree_view_column_set_sort_order(tc, settings.sortDescending ? GTK_SORT_DESCENDING : GTK_SORT_ASCENDING);
    }
    g_list_free(cols);
    selectionUpdating = false;
    if (!sel.empty()) select(sel);
    updateStatusRight();
}

void App::refreshTracks(const std::vector<Track*>& changed) {
    if (changed.empty()) return;
    GtkTreeModel* m = GTK_TREE_MODEL(store);
    GtkTreeIter it;
    int row = 0;
    bool ok = gtk_tree_model_get_iter_first(m, &it);
    while (ok) {
        int idx = -1;
        gtk_tree_model_get(m, &it, kColIndex, &idx, -1);
        if (idx >= 0)
            for (auto* t : changed)
                if (tracks[size_t(idx)].get() == t) {
                    fillRow(*this, &it, idx, row);
                    break;
                }
        ok = gtk_tree_model_iter_next(m, &it);
        row++;
    }
    updateStatusRight();
}

void App::refreshAll() {
    GtkTreeModel* m = GTK_TREE_MODEL(store);
    GtkTreeIter it;
    int row = 0;
    bool ok = gtk_tree_model_get_iter_first(m, &it);
    while (ok) {
        int idx = -1;
        gtk_tree_model_get(m, &it, kColIndex, &idx, -1);
        if (idx >= 0) fillRow(*this, &it, idx, row);
        ok = gtk_tree_model_iter_next(m, &it);
        row++;
    }
    updateStatusRight();
}

GtkWidget* buildFileList(App& app) {
    app.tree = gtk_tree_view_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(app.tree), "at-filelist");
    gtk_tree_view_set_rubber_banding(GTK_TREE_VIEW(app.tree), TRUE);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(app.tree), FALSE);
    gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(app.tree), TRUE);
    GtkTreeSelection* sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app.tree));
    gtk_tree_selection_set_mode(sel, GTK_SELECTION_MULTIPLE);
    app.setColumns();
    g_signal_connect(sel, "changed", G_CALLBACK(+[](GtkTreeSelection*, gpointer d) {
                         auto* a = static_cast<App*>(d);
                         if (a->selectionUpdating) return;
                         a->panelFromSelection();
                         a->updateStatusRight();
                     }),
                     &app);
    g_signal_connect(app.tree, "button-press-event", G_CALLBACK(onButton), &app);
    g_signal_connect(app.tree, "key-press-event", G_CALLBACK(onKey), &app);
    g_signal_connect(app.tree, "row-activated", G_CALLBACK(+[](GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, gpointer d) {
                         doPlay(*static_cast<App*>(d));
                     }),
                     &app);
    GtkWidget* sw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), app.tree);
    return sw;
}

void fillSortMenu(App& app, GtkWidget* menu) {
    GList* ch = gtk_container_get_children(GTK_CONTAINER(menu));
    for (GList* c = ch; c; c = c->next) gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(ch);
    App* a = &app;
    GSList* group = nullptr;
    auto radio = [&](const std::string& lbl, bool active, std::function<void()> cb) {
        GtkWidget* it = gtk_radio_menu_item_new_with_mnemonic(group, lbl.c_str());
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), active);
        connect(it, "activate", [it, cb] {
            if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(it))) cb();
        });
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    };
    radio("_Directory order", app.settings.sortColumn < 0, [a] { setSort(*a, -1, false); });
    for (size_t i = 0; i < app.settings.columns.size(); i++) {
        if (!app.settings.columns[i].visible) continue;
        int col = int(i);
        radio(app.settings.columns[i].name, app.settings.sortColumn == col, [a, col] { setSort(*a, col, a->settings.sortDescending); });
    }
    menuSeparator(menu);
    GtkWidget* desc = gtk_check_menu_item_new_with_mnemonic("D_escending");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desc), app.settings.sortDescending);
    connect(desc, "toggled", [a, desc] { setSort(*a, a->settings.sortColumn, gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(desc))); });
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), desc);
    menuSeparator(menu);
    menuItem(menu, "Auto-size all _columns", [a] { autosize(*a, -1); });
    gtk_widget_show_all(menu);
}

void showContextMenu(App& app, GdkEvent* ev) {
    App* a = &app;
    GtkWidget* m = gtk_menu_new();
    menuItem(m, "_Save tag", [a] { doSave(*a); });
    menuItem(m, "_Remove tag", [a] { doRemoveTags(*a); });
    menuItem(m, "E_xtended Tags...", [a] { showExtendedTags(*a); });
    menuSeparator(m);
    menuItem(m, "Cu_t", [a] { doCutTags(*a); });
    menuItem(m, "_Copy", [a] { doCopyTags(*a); });
    menuItem(m, "_Paste", [a] { doPasteTags(*a); });
    menuItem(m, "Copy as te_xt", [a] { doCopyAsText(*a); });
    menuSeparator(m);
    GtkWidget* conv = subMenu(m, "C_onvert");
    menuItem(conv, "_Tag - Filename...", [a] { showTagToFilename(*a); });
    menuItem(conv, "_Filename - Tag...", [a] { showFilenameToTag(*a); });
    menuItem(conv, "F_ilename - Filename...", [a] { showFilenameToFilename(*a); });
    menuItem(conv, "Te_xt file - Tag...", [a] { showTextfileToTag(*a); });
    menuItem(conv, "T_ag - Tag...", [a] { showTagToTag(*a); });
    GtkWidget* act = subMenu(m, "_Actions");
    menuItem(act, "_Actions...", [a] { showActions(*a); });
    menuItem(act, "Actions (_Quick)...", [a] { showQuickAction(*a); });
    menuSeparator(act);
    for (const auto& g : loadActionGroups(actionsDir())) {
        std::string name = g.name;
        GtkWidget* it = gtk_menu_item_new_with_label(name.c_str());
        connect(it, "activate", [a, name] { runActionGroup(*a, name); });
        gtk_menu_shell_append(GTK_MENU_SHELL(act), it);
    }
    GtkWidget* ts = subMenu(m, "Tag _Sources");
    menuItem(ts, "_MusicBrainz...", [a] { showTagSource(*a, 0); });
    menuItem(ts, "_Discogs...", [a] { showTagSource(*a, 1); });
    GtkWidget* cov = subMenu(m, "Co_ver");
    menuItem(cov, "_Add cover...", [a] { doCoverAdd(*a); });
    menuItem(cov, "_Extract cover...", [a] { doCoverExtract(*a); });
    menuItem(cov, "_Remove cover", [a] { doCoverRemove(*a); });
    menuSeparator(m);
    menuItem(m, "Pl_ay", [a] { doPlay(*a); });
    menuItem(m, "_Open containing folder", [a] { doOpenFolder(*a); });
    if (!app.settings.tools.empty()) {
        GtkWidget* tools = subMenu(m, "T_ools");
        for (const auto& t : app.settings.tools) {
            auto p = split(t, "|");
            if (p.size() < 2) continue;
            std::string tool = t;
            GtkWidget* it = gtk_menu_item_new_with_label(p[0].c_str());
            connect(it, "activate", [a, tool] { doRunTool(*a, tool); });
            gtk_menu_shell_append(GTK_MENU_SHELL(tools), it);
        }
    }
    menuSeparator(m);
    menuItem(m, "Re_name...", [a] { doRename(*a); });
    menuItem(m, "Copy _to...", [a] { doCopyMoveFiles(*a, false); });
    menuItem(m, "_Move to...", [a] { doCopyMoveFiles(*a, true); });
    menuItem(m, "Re_move from list", [a] { doRemoveFromList(*a); });
    menuItem(m, "_Delete...", [a] { doDeleteFiles(*a); });
    menuSeparator(m);
    menuItem(m, "Propert_ies...", [a] { showProperties(*a); });
    gtk_widget_show_all(m);
    if (ev && ev->type == GDK_BUTTON_PRESS)
        gtk_menu_popup_at_pointer(GTK_MENU(m), ev);
    else
        gtk_menu_popup_at_widget(GTK_MENU(m), app.tree, GDK_GRAVITY_CENTER, GDK_GRAVITY_NORTH_WEST, ev);
}

}  // namespace atgui
