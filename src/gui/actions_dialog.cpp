// Actions (Alt+6): action groups with check boxes, the group editor and the action editor,
// plus Actions (Quick) (Alt+7) for a single action that is not saved.
#include <algorithm>
#include <cstdio>

#include "actions.hpp"
#include "app.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

const std::vector<std::string> kFieldChoices = {"_ALL", "TITLE", "ARTIST", "ALBUM", "ALBUMARTIST", "YEAR", "TRACK", "GENRE",
                                                "COMMENT", "COMPOSER", "DISCNUMBER", "PUBLISHER", "UNSYNCEDLYRICS", "_FILENAME",
                                                "_DIRECTORY"};

struct ActionForm {
    GtkWidget* box = nullptr;
    std::function<Action()> get;
};

ActionForm buildForm(App& app, const Action& init) {
    ActionForm f;
    GtkWidget* g = grid();
    f.box = g;
    int r = 0;
    Action base = init;
    auto fieldCombo = [&](const std::string& v) { return comboEntry(kFieldChoices, v.empty() ? "_ALL" : v); };
    auto withHelp = [&](GtkWidget* w) {
        GtkWidget* row = hbox(4);
        gtk_box_pack_start(GTK_BOX(row), w, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), formatHelpButton(app, w), FALSE, FALSE, 0);
        return row;
    };
    switch (init.type) {
    case ActionType::Replace:
    case ActionType::ReplaceRegex: {
        bool rx = init.type == ActionType::ReplaceRegex;
        GtkWidget* field = fieldCombo(init.field);
        GtkWidget* from = entry(init.p1);
        GtkWidget* to = entry(init.p2);
        GtkWidget* cs = check("_case-sensitive comparison", init.caseSensitive);
        GtkWidget* ww = check("only as _whole word", init.wholeWord);
        gridRow(g, r++, "Field:", field);
        gridRow(g, r++, rx ? "Regular expression:" : "Original:", from);
        gridRow(g, r++, rx ? "Replace matches with:" : "Replace with:", to);
        gtk_grid_attach(GTK_GRID(g), cs, 1, r++, 2, 1);
        if (!rx) gtk_grid_attach(GTK_GRID(g), ww, 1, r++, 2, 1);
        if (rx) gtk_grid_attach(GTK_GRID(g), label("$1 or \\1 insert groups; \\u \\l \\U \\L \\E change case.", true), 1, r++, 2, 1);
        f.get = [base, field, from, to, cs, ww, rx] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            a.p1 = entryText(from);
            a.p2 = entryText(to);
            a.caseSensitive = checked(cs);
            a.wholeWord = !rx && checked(ww);
            return a;
        };
        break;
    }
    case ActionType::CaseConversion: {
        GtkWidget* field = fieldCombo(init.field);
        GtkWidget* mode = combo({"lower case", "UPPER CASE", "Mixed Case", "Sentence", "First letter of each word upper"}, init.mode);
        GtkWidget* chars = entry(init.chars);
        gridRow(g, r++, "Field:", field);
        gridRow(g, r++, "Case conversion:", mode);
        gridRow(g, r++, "Words begin after any of:", chars);
        f.get = [base, field, mode, chars] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            a.mode = std::max(0, comboIndex(mode));
            a.chars = entryText(chars);
            return a;
        };
        break;
    }
    case ActionType::FormatValue: {
        GtkWidget* field = fieldCombo(init.field == "_ALL" ? "TITLE" : init.field);
        GtkWidget* fmt = comboEntry({}, init.p1);
        gridRow(g, r++, "Field:", field);
        gridRow(g, r++, "Format string:", withHelp(fmt));
        gtk_grid_attach(GTK_GRID(g), label("_FILENAME renames the file ('/' creates directories); _DIRECTORY renames its folder.", true),
                        1, r++, 2, 1);
        f.get = [base, field, fmt] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            a.p1 = comboEntryText(fmt);
            return a;
        };
        break;
    }
    case ActionType::GuessValues: {
        GtkWidget* src = comboEntry({"%_filename%", "%title%", "%comment%", "%_directory%"}, init.p1.empty() ? "%_filename%" : init.p1);
        GtkWidget* pat = comboEntry({"%artist% - %title%", "%track% %title%"}, init.p2);
        gridRow(g, r++, "Source format:", withHelp(src));
        gridRow(g, r++, "Guessing pattern:", pat);
        f.get = [base, src, pat] {
            Action a = base;
            a.p1 = comboEntryText(src);
            a.p2 = comboEntryText(pat);
            return a;
        };
        break;
    }
    case ActionType::RemoveFields:
    case ActionType::RemoveFieldsExcept: {
        GtkWidget* fields = entry(init.field == "_ALL" ? "" : init.field);
        gridRow(g, r++, init.type == ActionType::RemoveFields ? "Fields to remove (semicolon-separated):" : "Fields to leave (semicolon-separated):",
                fields);
        gtk_grid_attach(GTK_GRID(g), label("Wildcards work (MUSICBRAINZ*). PICTURE stands for the embedded covers.", true), 1, r++, 2, 1);
        f.get = [base, fields] {
            Action a = base;
            a.field = asciiUpper(trim(entryText(fields)));
            return a;
        };
        break;
    }
    case ActionType::SplitField:
    case ActionType::MergeFields: {
        GtkWidget* field = fieldCombo(init.field == "_ALL" ? "ARTIST" : init.field);
        GtkWidget* sep = entry(init.p1.empty() ? "; " : init.p1);
        gridRow(g, r++, "Field:", field);
        gridRow(g, r++, "Separator:", sep);
        f.get = [base, field, sep] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            a.p1 = entryText(sep);
            return a;
        };
        break;
    }
    case ActionType::RemoveDuplicates: {
        GtkWidget* field = fieldCombo(init.field);
        gridRow(g, r++, "Field:", field);
        f.get = [base, field] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            return a;
        };
        break;
    }
    case ActionType::ImportCover:
    case ActionType::ExportCover: {
        bool imp = init.type == ActionType::ImportCover;
        GtkWidget* name = comboEntry(imp ? std::vector<std::string>{"folder.*", "cover.*", "front.*", "*.jpg", "%album%.jpg"}
                                         : std::vector<std::string>{"folder", "cover", "%album%", "%artist% - %album%"},
                                     init.p1.empty() ? (imp ? "folder.*" : "folder") : init.p1);
        gridRow(g, r++, imp ? "Format string for image filename:" : "Format string for filename (no extension):", withHelp(name));
        GtkWidget* type = combo(pictureTypeNames(), imp ? init.mode : 3);
        GtkWidget* del = check("_Delete existing cover art", init.flag);
        if (imp) {
            gridRow(g, r++, "Import cover as:", type);
            gtk_grid_attach(GTK_GRID(g), del, 1, r++, 2, 1);
            gtk_grid_attach(GTK_GRID(g), label("Relative to each file's directory; * and ? match any characters.", true), 1, r++, 2, 1);
        }
        f.get = [base, name, type, del, imp] {
            Action a = base;
            a.field.clear();
            a.p1 = comboEntryText(name);
            if (imp) {
                a.mode = std::max(0, comboIndex(type));
                a.flag = checked(del);
            }
            return a;
        };
        break;
    }
    case ActionType::ImportText:
    case ActionType::ExportText: {
        GtkWidget* field = fieldCombo(init.field == "_ALL" ? "UNSYNCEDLYRICS" : init.field);
        GtkWidget* name = comboEntry({"%_filename%.txt", "%_filename%.lrc", "lyrics/%title%.txt"}, init.p1.empty() ? "%_filename%.txt" : init.p1);
        gridRow(g, r++, "Field:", field);
        gridRow(g, r++, "Format string for filename:", withHelp(name));
        f.get = [base, field, name] {
            Action a = base;
            a.field = asciiUpper(trim(comboEntryText(field)));
            a.p1 = comboEntryText(name);
            return a;
        };
        break;
    }
    case ActionType::SetCoverProperties: {
        GtkWidget* type = combo(pictureTypeNames(), init.mode ? init.mode : 3);
        GtkWidget* desc = entry(init.p1);
        GtkWidget* keep = check("_Keep the descriptions", init.flag);
        gridRow(g, r++, "Cover type:", type);
        gridRow(g, r++, "Cover description:", desc);
        gtk_grid_attach(GTK_GRID(g), keep, 1, r++, 2, 1);
        f.get = [base, type, desc, keep] {
            Action a = base;
            a.field.clear();
            a.mode = std::max(0, comboIndex(type));
            a.p1 = entryText(desc);
            a.flag = checked(keep);
            return a;
        };
        break;
    }
    case ActionType::AdjustCover: {
        GtkWidget* size = spin(16, 10000, 10, double(leadingInt(init.p1, 500)), 0);
        GtkWidget* scale = combo({"Scale proportionally", "Crop to square", "Scale to square"}, int(leadingInt(init.p2, 0)));
        GtkWidget* fmt = comboIds({{"", "Original"}, {"jpeg", "JPEG"}, {"png", "PNG"}}, init.chars == "jpeg" || init.chars == "png" ? init.chars : "");
        GtkWidget* q = spin(1, 100, 1, init.mode > 0 ? init.mode : 90, 0);
        gridRow(g, r++, "Max. size (pixels):", size);
        gridRow(g, r++, "Scaling:", scale);
        gridRow(g, r++, "Format:", fmt);
        gridRow(g, r++, "JPEG quality:", q);
        f.get = [base, size, scale, fmt, q] {
            Action a = base;
            a.field.clear();
            a.p1 = std::to_string(int(spinValue(size)));
            a.p2 = std::to_string(std::max(0, comboIndex(scale)));
            a.chars = comboId(fmt);
            a.mode = int(spinValue(q));
            return a;
        };
        break;
    }
    }
    return f;
}

int typeIndex(ActionType t) {
    const auto& ts = actionTypes();
    for (size_t i = 0; i < ts.size(); i++)
        if (ts[i].type == t) return int(i);
    return 0;
}

std::vector<std::string> typeNames() {
    std::vector<std::string> v;
    for (const auto& t : actionTypes()) v.push_back(t.name);
    return v;
}

// Edits one action. onOk gets the result. With allowTypeChange the type can be picked.
void editAction(App& app, GtkWindow* parent, const Action& init, const std::string& title, const std::string& okLabel,
                std::function<void(const Action&)> onOk, const std::string& dialogId) {
    GtkWidget* w = dialogWindow(parent, title, 560, 300);
    app.dialogs[dialogId] = w;
    App* a = &app;
    connect(w, "destroy", [a, dialogId] { a->dialogs.erase(dialogId); });
    GtkWidget* box = vbox(8, 12);
    GtkWidget* typeRow = hbox(8);
    gtk_box_pack_start(GTK_BOX(typeRow), label("Action type:"), FALSE, FALSE, 0);
    GtkWidget* type = combo(typeNames(), typeIndex(init.type));
    gtk_box_pack_start(GTK_BOX(typeRow), type, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), typeRow, FALSE, FALSE, 0);
    GtkWidget* holder = vbox(0);
    gtk_box_pack_start(GTK_BOX(box), frame("", holder), TRUE, TRUE, 0);
    auto form = std::make_shared<ActionForm>(buildForm(app, init));
    gtk_box_pack_start(GTK_BOX(holder), form->box, TRUE, TRUE, 0);
    onChanged(type, [a, type, holder, form] {
        int i = comboIndex(type);
        if (i < 0) return;
        Action x = form->get();
        x.type = actionTypes()[size_t(i)].type;
        gtk_widget_destroy(form->box);
        *form = buildForm(*a, x);
        gtk_box_pack_start(GTK_BOX(holder), form->box, TRUE, TRUE, 0);
        gtk_widget_show_all(holder);
    });
    GtkWidget* ok = button(okLabel, [w, form, onOk] {
        Action x = form->get();
        gtk_widget_destroy(w);
        onOk(x);
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

std::string groupPath(const std::string& name) { return joinPath(actionsDir(), name + ".mta"); }

std::vector<std::string> enabledGroups(App& app) { return app.settings.historyOf("actions_enabled", {}); }

void setEnabled(App& app, const std::string& name, bool on) {
    auto& v = app.settings.history["actions_enabled"];
    v.erase(std::remove(v.begin(), v.end(), name), v.end());
    if (on) v.push_back(name);
}

void runGroups(App& app, const std::vector<ActionGroup>& groups, const std::string& undoName) {
    auto ts = app.selectedOrAll();
    if (ts.empty() || groups.empty()) return;
    if (!app.maybeSavePanel()) return;
    std::vector<Action> acts;
    for (const auto& g : groups) acts.insert(acts.end(), g.actions.begin(), g.actions.end());
    UndoStep step = app.beginStep(undoName, ts);
    App* a = &app;
    auto res = runActions(acts, ts, app.settings.write, app.settings.rename,
                          [a](size_t d, size_t n) { if (n > 20) a->progress("Applying actions to file", d, n); });
    app.commitStep(std::move(step), ts);
    app.refreshTracks(ts);
    app.panelFromSelection();
    std::string msg = "Actions: tags changed in " + std::to_string(res.changed) + " of " + std::to_string(ts.size()) + " files";
    if (res.renamed) msg += ", " + std::to_string(res.renamed) + " renamed";
    app.showErrors(res.errors, msg + ".");
}

void editGroup(App& app, GtkWindow* parent, const std::string& name, std::function<void()> onSaved);

}  // namespace

void runActionGroup(App& app, const std::string& name) {
    ActionGroup g;
    if (!loadActionGroup(groupPath(name), g)) {
        errorDialog(GTK_WINDOW(app.window), "Cannot read the action group \"" + name + "\".");
        return;
    }
    runGroups(app, {g}, name);
}

namespace {

void editGroup(App& app, GtkWindow* parent, const std::string& origName, std::function<void()> onSaved) {
    auto group = std::make_shared<ActionGroup>();
    if (!origName.empty()) loadActionGroup(groupPath(origName), *group);
    group->name = origName;
    GtkWidget* w = dialogWindow(parent, origName.empty() ? "New action group" : "Edit action group", 640, 420);
    app.dialogs["action-group"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("action-group"); });
    GtkWidget* box = vbox(8, 12);
    GtkWidget* nameRow = hbox(8);
    gtk_box_pack_start(GTK_BOX(nameRow), label("Name of action group:"), FALSE, FALSE, 0);
    GtkWidget* nameE = entry(origName.empty() ? "New action group" : origName);
    gtk_box_pack_start(GTK_BOX(nameRow), nameE, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), nameRow, FALSE, FALSE, 0);
    GtkListStore* store = gtk_list_store_new(1, G_TYPE_STRING);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv),
                                gtk_tree_view_column_new_with_attributes("Actions", gtk_cell_renderer_text_new(), "text", 0, nullptr));
    auto fill = [store, group] {
        gtk_list_store_clear(store);
        for (const auto& x : group->actions)
            gtk_list_store_insert_with_values(store, nullptr, -1, 0, actionDescription(x).c_str(), -1);
    };
    fill();
    auto cur = [tv]() -> int {
        GtkTreeModel* m;
        GtkTreeIter it;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return -1;
        GtkTreePath* p = gtk_tree_model_get_path(m, &it);
        int i = gtk_tree_path_get_indices(p)[0];
        gtk_tree_path_free(p);
        return i;
    };
    auto selectRow = [tv](int i) {
        if (i < 0) return;
        GtkTreePath* p = gtk_tree_path_new_from_indices(i, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), p);
        gtk_tree_path_free(p);
    };
    GtkWidget* body = hbox(8);
    gtk_box_pack_start(GTK_BOX(body), scrolled(tv, 200), TRUE, TRUE, 0);
    GtkWidget* side = vbox(4);
    GtkWindow* self = GTK_WINDOW(w);
    gtk_box_pack_start(GTK_BOX(side), button("_New...", [a, self, group, fill, selectRow] {
                           Action x;
                           editAction(*a, self, x, "New action", "_OK", [group, fill, selectRow](const Action& r) {
                               group->actions.push_back(r);
                               fill();
                               selectRow(int(group->actions.size()) - 1);
                           }, "action-edit");
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Edit...", [a, self, group, fill, cur, selectRow] {
                           int i = cur();
                           if (i < 0) return;
                           editAction(*a, self, group->actions[size_t(i)], "Edit action", "_OK",
                                      [group, fill, i, selectRow](const Action& r) {
                                          group->actions[size_t(i)] = r;
                                          fill();
                                          selectRow(i);
                                      }, "action-edit");
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Delete", [group, fill, cur] {
                           int i = cur();
                           if (i < 0) return;
                           group->actions.erase(group->actions.begin() + i);
                           fill();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("Move _up", [group, fill, cur, selectRow] {
                           int i = cur();
                           if (i <= 0) return;
                           std::swap(group->actions[size_t(i)], group->actions[size_t(i - 1)]);
                           fill();
                           selectRow(i - 1);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("Move do_wn", [group, fill, cur, selectRow] {
                           int i = cur();
                           if (i < 0 || size_t(i + 1) >= group->actions.size()) return;
                           std::swap(group->actions[size_t(i)], group->actions[size_t(i + 1)]);
                           fill();
                           selectRow(i + 1);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), side, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), body, TRUE, TRUE, 0);
    g_signal_connect(tv, "row-activated", G_CALLBACK(+[](GtkTreeView* t, GtkTreePath*, GtkTreeViewColumn*, gpointer) {
                         // Double click = Edit: find the Edit button next to the list.
                         GtkWidget* body2 = gtk_widget_get_parent(gtk_widget_get_parent(GTK_WIDGET(t)));
                         GList* ch = gtk_container_get_children(GTK_CONTAINER(body2));
                         GtkWidget* side2 = GTK_WIDGET(g_list_last(ch)->data);
                         g_list_free(ch);
                         GList* bs = gtk_container_get_children(GTK_CONTAINER(side2));
                         if (bs && bs->next) gtk_button_clicked(GTK_BUTTON(bs->next->data));
                         g_list_free(bs);
                     }),
                     nullptr);
    GtkWidget* save = button("_OK", [a, w, nameE, group, origName, onSaved] {
        std::string n = trim(entryText(nameE));
        if (n.empty() || n.find('/') != std::string::npos) {
            errorDialog(GTK_WINDOW(w), "The description contains invalid characters.\n\nPlease use another description.");
            return;
        }
        if (n != origName && fileExists(groupPath(n)) && !confirm(GTK_WINDOW(w), "An item of this name already exists, overwrite?"))
            return;
        group->name = n;
        if (!saveActionGroup(groupPath(n), *group)) {
            errorDialog(GTK_WINDOW(w), "Cannot write " + groupPath(n));
            return;
        }
        if (!origName.empty() && n != origName) {
            std::remove(groupPath(origName).c_str());
            bool was = false;
            for (const auto& e : enabledGroups(*a)) was |= e == origName;
            setEnabled(*a, origName, false);
            if (was) setEnabled(*a, n, true);
        }
        gtk_widget_destroy(w);
        a->actionsChanged();
        onSaved();
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), save}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

}  // namespace

void showActions(App& app) {
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), "Actions", 720, 480);
    app.dialogs["actions"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("actions"); });
    GtkWidget* box = vbox(8, 12);
    GtkListStore* store = gtk_list_store_new(2, G_TYPE_BOOLEAN, G_TYPE_STRING);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    GtkCellRenderer* tog = gtk_cell_renderer_toggle_new();
    g_signal_connect(tog, "toggled", G_CALLBACK(+[](GtkCellRendererToggle*, gchar* path, gpointer d) {
                         auto* st = GTK_LIST_STORE(d);
                         GtkTreeIter it;
                         if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(st), &it, path)) return;
                         gboolean on;
                         gtk_tree_model_get(GTK_TREE_MODEL(st), &it, 0, &on, -1);
                         gtk_list_store_set(st, &it, 0, !on, -1);
                     }),
                     store);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("", tog, "active", 0, nullptr));
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("Action groups", gtk_cell_renderer_text_new(),
                                                                                           "text", 1, nullptr));
    GtkListStore* detail = gtk_list_store_new(1, G_TYPE_STRING);
    GtkWidget* dv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(detail));
    g_object_unref(detail);
    gtk_tree_view_append_column(GTK_TREE_VIEW(dv), gtk_tree_view_column_new_with_attributes("Actions of the selected group",
                                                                                           gtk_cell_renderer_text_new(), "text", 0, nullptr));
    auto fill = [a, store] {
        auto enabled = enabledGroups(*a);
        gtk_list_store_clear(store);
        for (const auto& g : loadActionGroups(actionsDir())) {
            bool on = std::find(enabled.begin(), enabled.end(), g.name) != enabled.end();
            gtk_list_store_insert_with_values(store, nullptr, -1, 0, on, 1, g.name.c_str(), -1);
        }
    };
    fill();
    auto current = [tv]() -> std::string {
        GtkTreeModel* m;
        GtkTreeIter it;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return "";
        gchar* n = nullptr;
        gtk_tree_model_get(m, &it, 1, &n, -1);
        std::string s = n ? n : "";
        g_free(n);
        return s;
    };
    auto showDetail = [detail, current] {
        gtk_list_store_clear(detail);
        ActionGroup g;
        std::string n = current();
        if (n.empty() || !loadActionGroup(groupPath(n), g)) return;
        for (const auto& x : g.actions) gtk_list_store_insert_with_values(detail, nullptr, -1, 0, actionDescription(x).c_str(), -1);
    };
    connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed", showDetail);
    // Save the check boxes back into the settings.
    auto saveChecks = [a, store] {
        a->settings.history["actions_enabled"].clear();
        GtkTreeIter it;
        bool ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &it);
        while (ok) {
            gboolean on;
            gchar* n;
            gtk_tree_model_get(GTK_TREE_MODEL(store), &it, 0, &on, 1, &n, -1);
            if (on) setEnabled(*a, n, true);
            g_free(n);
            ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &it);
        }
    };
    GtkWidget* body = hbox(8);
    GtkWidget* lists = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_pack1(GTK_PANED(lists), scrolled(tv, 160), TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(lists), scrolled(dv, 100), TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(body), lists, TRUE, TRUE, 0);
    GtkWidget* side = vbox(4);
    GtkWindow* self = GTK_WINDOW(w);
    gtk_box_pack_start(GTK_BOX(side), button("_New...", [a, self, fill, saveChecks] {
                           saveChecks();
                           editGroup(*a, self, "", fill);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Edit...", [a, self, fill, current, saveChecks, showDetail] {
                           std::string n = current();
                           if (n.empty()) return;
                           saveChecks();
                           editGroup(*a, self, n, [fill, showDetail] {
                               fill();
                               showDetail();
                           });
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("D_uplicate", [a, fill, current, saveChecks] {
                           std::string n = current();
                           if (n.empty()) return;
                           saveChecks();
                           ActionGroup g;
                           loadActionGroup(groupPath(n), g);
                           std::string copy = "Copy of " + n;
                           for (int k = 2; fileExists(groupPath(copy)); k++) copy = "Copy of " + n + " (" + std::to_string(k) + ")";
                           saveActionGroup(groupPath(copy), g);
                           fill();
                           a->actionsChanged();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Delete", [a, w, fill, current, saveChecks] {
                           std::string n = current();
                           if (n.empty() || !confirm(GTK_WINDOW(w), "Delete the action group \"" + n + "\"?")) return;
                           saveChecks();
                           std::remove(groupPath(n).c_str());
                           setEnabled(*a, n, false);
                           fill();
                           a->actionsChanged();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(side), button("_Import .mta...", [a, w, fill, saveChecks] {
                           std::string last = homeDir();
                           auto files = chooseFiles(GTK_WINDOW(w), "Import action groups", {{"Action groups", {"*.mta"}}}, last);
                           saveChecks();
                           for (const auto& f : files) {
                               ActionGroup g;
                               if (loadActionGroup(f, g)) saveActionGroup(groupPath(g.name), g);
                           }
                           fill();
                           a->actionsChanged();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("Open _folder", [] {
                           std::string uri = "file://" + actionsDir();
                           if (!testHooks().active) g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), side, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), body, TRUE, TRUE, 0);
    auto n = app.selectedOrAll().size();
    gtk_box_pack_start(GTK_BOX(box), label("Checked groups are applied in this order to the " + std::to_string(n) +
                                               (app.selected().empty() ? " files in the list." : " selected files."),
                                           true),
                       FALSE, FALSE, 0);
    GtkWidget* ok = button("_OK", [a, w, store, saveChecks] {
        saveChecks();
        std::vector<ActionGroup> groups;
        GtkTreeIter it;
        bool more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &it);
        while (more) {
            gboolean on;
            gchar* nm;
            gtk_tree_model_get(GTK_TREE_MODEL(store), &it, 0, &on, 1, &nm, -1);
            ActionGroup g;
            if (on && loadActionGroup(groupPath(nm), g)) groups.push_back(g);
            g_free(nm);
            more = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &it);
        }
        gtk_widget_destroy(w);
        if (groups.empty()) {
            infoDialog(GTK_WINDOW(a->window), "Please enable at least one action group via the check boxes when using this feature.");
            return;
        }
        std::string name = groups.size() == 1 ? groups[0].name : "Actions";
        runGroups(*a, groups, name);
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w, saveChecks] {
                                                  saveChecks();
                                                  gtk_widget_destroy(w);
                                              }),
                                              ok}),
                     FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void showQuickAction(App& app) {
    Action init;
    std::string last = app.settings.historyOf("quick_type", {}).empty() ? "" : app.settings.historyOf("quick_type", {})[0];
    for (const auto& t : actionTypes())
        if (last == t.name) init.type = t.type;
    App* a = &app;
    editAction(app, GTK_WINDOW(app.window), init, "Actions (Quick)", "_Run", [a](const Action& x) {
        a->settings.remember("quick_type", actionTypeName(x.type));
        ActionGroup g;
        g.name = actionTypeName(x.type);
        g.actions = {x};
        runGroups(*a, {g}, g.name);
    }, "quick-action");
}

}  // namespace atgui
