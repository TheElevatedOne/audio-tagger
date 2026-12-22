// Export (Ctrl+E) with .mte templates (list, edit, new, delete) and the playlist generator.
#include <algorithm>
#include <map>

#include "app.hpp"
#include "exporter.hpp"
#include "playlist.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

void editTemplate(App& app, GtkWindow* parent, const std::string& path, std::function<void()> onSaved) {
    std::string text;
    readFile(path, text);
    GtkWidget* w = dialogWindow(parent, "Edit export configuration - " + baseName(path), 760, 560);
    app.dialogs["export-edit"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("export-edit"); });
    GtkWidget* box = vbox(6, 12);
    gtk_box_pack_start(GTK_BOX(box), label("$filename(ext,encoding) sets the extension and encoding (utf-8, utf-16, ansi). "
                                           "$loop(%field%) ... $loopend() repeats a block per distinct value.",
                                           true),
                       FALSE, FALSE, 0);
    GtkWidget* ta = textArea(text, true);
    gtk_box_pack_start(GTK_BOX(box), scrolled(ta, 300), TRUE, TRUE, 0);
    GtkWidget* save = button("_Save", [w, ta, path, onSaved] {
        if (!writeFile(path, textAreaText(ta))) {
            errorDialog(GTK_WINDOW(w), "Cannot write " + path);
            return;
        }
        gtk_widget_destroy(w);
        onSaved();
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), save}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

}  // namespace

void showExport(App& app) {
    if (app.tracks.empty()) {
        app.setStatus("There are no files to export.");
        return;
    }
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), "Export", 640, 480);
    app.dialogs["export"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("export"); });
    GtkWidget* box = vbox(8, 12);
    GtkListStore* store = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("Export configuration", gtk_cell_renderer_text_new(),
                                                                                           "text", 0, nullptr));
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("Format", gtk_cell_renderer_text_new(), "text", 1, nullptr));
    auto fill = [a, store, tv] {
        gtk_list_store_clear(store);
        int sel = 0, i = 0;
        for (const auto& t : listExportTemplates(exportDir())) {
            gtk_list_store_insert_with_values(store, nullptr, -1, 0, t.name.c_str(), 1, (t.extension + ", " + t.encoding).c_str(), 2,
                                              t.path.c_str(), -1);
            if (t.name == a->settings.exportTemplate) sel = i;
            i++;
        }
        GtkTreePath* p = gtk_tree_path_new_from_indices(sel, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), p);
        gtk_tree_path_free(p);
    };
    auto current = [tv]() -> std::string {
        GtkTreeModel* m;
        GtkTreeIter it;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return "";
        gchar* p = nullptr;
        gtk_tree_model_get(m, &it, 2, &p, -1);
        std::string s = p ? p : "";
        g_free(p);
        return s;
    };
    GtkWidget* body = hbox(8);
    gtk_box_pack_start(GTK_BOX(body), scrolled(tv, 180), TRUE, TRUE, 0);
    GtkWidget* side = vbox(4);
    GtkWindow* self = GTK_WINDOW(w);
    GtkWidget* out = entry("");
    auto suggest = [a, out, current] {
        ExportTemplate t;
        std::string err;
        std::string p = current();
        if (p.empty() || !loadExportTemplate(p, t, err)) return;
        std::string dir = a->settings.exportDir.empty() ? (a->currentDir.empty() ? homeDir() : a->currentDir) : a->settings.exportDir;
        std::string name = t.defaultName.empty() ? "export." + t.extension : t.defaultName;
        gtk_entry_set_text(GTK_ENTRY(out), joinPath(dir, name).c_str());
    };
    connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed", suggest);
    gtk_box_pack_start(GTK_BOX(side), button("_New...", [a, self, fill] {
                           std::string name = "New export";
                           if (!askText(self, "New export configuration", "Name of new export configuration:", name)) return;
                           name = trim(name);
                           if (name.empty() || name.find('/') != std::string::npos) return;
                           std::string p = joinPath(exportDir(), name + ".mte");
                           if (!fileExists(p))
                               writeFile(p, "$filename(txt,utf-8)Header\n$loop(%_path%)%artist% - %title%\n$loopend()Footer\n");
                           a->settings.exportTemplate = name;
                           fill();
                           editTemplate(*a, self, p, fill);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Edit...", [a, self, fill, current] {
                           std::string p = current();
                           if (!p.empty()) editTemplate(*a, self, p, fill);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("D_uplicate", [a, fill, current] {
                           std::string p = current();
                           if (p.empty()) return;
                           std::string text;
                           readFile(p, text);
                           std::string n = "Copy of " + stem(p);
                           writeFile(joinPath(exportDir(), n + ".mte"), text);
                           a->settings.exportTemplate = n;
                           fill();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("_Delete", [self, fill, current] {
                           std::string p = current();
                           if (p.empty() || !confirm(self, "Delete export configuration \"" + stem(p) + "\"?")) return;
                           std::remove(p.c_str());
                           fill();
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), button("Open _folder", [] {
                           std::string uri = "file://" + exportDir();
                           if (!testHooks().active) g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), side, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), body, TRUE, TRUE, 0);
    GtkWidget* frow = hbox(4);
    gtk_box_pack_start(GTK_BOX(frow), label("Export file name:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(frow), out, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(frow), button("_Browse...", [a, self, out] {
                           std::string cur = entryText(out);
                           std::string last = dirName(cur);
                           std::string p = chooseFile(self, true, "Select export file", {}, baseName(cur), last);
                           if (!p.empty()) gtk_entry_set_text(GTK_ENTRY(out), p.c_str());
                           (void)a;
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), frow, FALSE, FALSE, 0);
    GtkWidget* selOnly = check("Only _selected files", !app.selected().empty());
    gtk_widget_set_sensitive(selOnly, !app.selected().empty());
    GtkWidget* perDir = check("One _file per directory (written next to the files)", false);
    GtkWidget* append = check("_Append data", false);
    GtkWidget* bom = check("Write _BOM", false);
    GtkWidget* opts = hbox(12);
    for (auto* c : {selOnly, perDir, append, bom}) gtk_box_pack_start(GTK_BOX(opts), c, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), opts, FALSE, FALSE, 0);
    fill();
    suggest();
    GtkWidget* ok = button("_OK", [a, w, current, out, selOnly, perDir, append, bom] {
        ExportTemplate t;
        std::string err;
        std::string p = current();
        if (p.empty() || !loadExportTemplate(p, t, err)) {
            errorDialog(GTK_WINDOW(w), err.empty() ? "Please select an export configuration." : err);
            return;
        }
        auto list = checked(selOnly) ? a->selected() : a->all();
        std::vector<const Track*> ts(list.begin(), list.end());
        std::string outPath = entryText(out);
        a->settings.exportTemplate = t.name;
        std::vector<std::string> written;
        if (checked(perDir)) {
            std::map<std::string, std::vector<const Track*>> byDir;
            std::vector<std::string> order;
            for (const Track* x : ts) {
                std::string d = dirName(x->path);
                if (!byDir.count(d)) order.push_back(d);
                byDir[d].push_back(x);
            }
            for (const auto& d : order) {
                std::string op = joinPath(d, baseName(outPath));
                if (!exportToFile(t, byDir[d], op, checked(append), checked(bom), err)) {
                    errorDialog(GTK_WINDOW(w), err);
                    return;
                }
                written.push_back(op);
            }
        } else {
            if (outPath.empty()) return;
            if (!exportToFile(t, ts, outPath, checked(append), checked(bom), err)) {
                errorDialog(GTK_WINDOW(w), err);
                return;
            }
            a->settings.exportDir = dirName(outPath);
            written.push_back(outPath);
        }
        gtk_widget_destroy(w);
        std::string msg = "Export processed " + std::to_string(ts.size()) + " files and wrote to file '" +
                          (written.size() == 1 ? written[0] : std::to_string(written.size()) + " files") + "'.";
        a->setStatus(msg);
        if (!testHooks().active && written.size() == 1 && confirm(GTK_WINDOW(a->window), msg + "\n\nDisplay Export file now?")) {
            gchar* uri = g_filename_to_uri(written[0].c_str(), nullptr, nullptr);
            if (uri) g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
            g_free(uri);
        }
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void showPlaylistGenerator(App& app) {
    if (app.tracks.empty()) return;
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), "Playlist Generator", 640, 460);
    app.dialogs["playlist-generator"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("playlist-generator"); });
    GtkWidget* box = vbox(6, 12);
    auto ph = app.settings.historyOf("pl_partition", {"%_directory%", "%album%", "%albumartist% - %album%", "%artist%", "%genre%", "%year%"});
    auto nh = app.settings.historyOf("pl_name", {"%_directory%", "%album%", "%albumartist% - %album%", "%artist%", "%genre%"});
    GtkWidget* part = comboEntry(ph, ph[0]);
    GtkWidget* name = comboEntry(nh, nh[0]);
    GtkWidget* base = entry("");
    gtk_entry_set_placeholder_text(GTK_ENTRY(base), "empty = next to the files of each playlist");
    GtkWidget* g = grid();
    GtkWidget* prow = hbox(4);
    gtk_box_pack_start(GTK_BOX(prow), part, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(prow), formatHelpButton(app, part), FALSE, FALSE, 0);
    GtkWidget* nrow = hbox(4);
    gtk_box_pack_start(GTK_BOX(nrow), name, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(nrow), formatHelpButton(app, name), FALSE, FALSE, 0);
    GtkWidget* brow = hbox(4);
    gtk_box_pack_start(GTK_BOX(brow), base, TRUE, TRUE, 0);
    GtkWindow* self = GTK_WINDOW(w);
    gtk_box_pack_start(GTK_BOX(brow), button("_Browse...", [a, self, base] {
                           std::string last = a->currentDir;
                           std::string d = chooseFolder(self, "Playlist directory", last);
                           if (!d.empty()) gtk_entry_set_text(GTK_ENTRY(base), d.c_str());
                       }),
                       FALSE, FALSE, 0);
    gridRow(g, 0, "Partition files by:", prow);
    gridRow(g, 1, "Format string for playlist filenames:", nrow);
    gridRow(g, 2, "Directory:", brow);
    gtk_box_pack_start(GTK_BOX(box), g, FALSE, FALSE, 0);
    GtkListStore* store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    GtkTreeViewColumn* c0 = gtk_tree_view_column_new_with_attributes("Playlist", gtk_cell_renderer_text_new(), "text", 0, nullptr);
    gtk_tree_view_column_set_expand(c0, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c0);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("Files", gtk_cell_renderer_text_new(), "text", 1, nullptr));
    GtkWidget* status = label("", true);
    gtk_box_pack_start(GTK_BOX(box), label("Preview:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), scrolled(tv, 160), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), status, FALSE, FALSE, 0);
    auto plan = [a, part, name, base] {
        auto list = a->selectedOrAll();
        std::vector<const Track*> ts(list.begin(), list.end());
        return planPlaylists(ts, comboEntryText(part), comboEntryText(name), trim(entryText(base)), a->settings.playlistUtf8);
    };
    auto update = [store, status, plan] {
        gtk_list_store_clear(store);
        auto p = plan();
        for (const auto& [path, list] : p)
            gtk_list_store_insert_with_values(store, nullptr, -1, 0, path.c_str(), 1, std::to_string(list.size()).c_str(), -1);
        gtk_label_set_text(GTK_LABEL(status), (std::to_string(p.size()) + (p.size() == 1 ? " Playlist" : " Playlists")).c_str());
    };
    connect(comboEntryEntry(part), "changed", update);
    connect(comboEntryEntry(name), "changed", update);
    connect(base, "changed", update);
    update();
    GtkWidget* ok = button("_OK", [a, w, plan, part, name] {
        a->settings.remember("pl_partition", comboEntryText(part));
        a->settings.remember("pl_name", comboEntryText(name));
        PlaylistOptions po;
        po.extended = a->settings.playlistExtended;
        po.relative = a->settings.playlistRelative;
        std::vector<std::string> errors;
        int n = 0;
        for (const auto& [path, list] : plan()) {
            std::string err;
            if (writePlaylist(path, list, po, err)) n++;
            else errors.push_back(err);
        }
        gtk_widget_destroy(w);
        a->showErrors(errors, "Generated " + std::to_string(n) + " playlists.");
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

}  // namespace atgui
