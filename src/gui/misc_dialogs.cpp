// Small windows: file properties, find, keyboard shortcuts, scripting reference and about.
#include <algorithm>

#include "app.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

GtkWidget* simpleWindow(App& app, const std::string& id, const std::string& title, int w, int h) {
    GtkWidget* win = dialogWindow(GTK_WINDOW(app.window), title, w, h);
    app.dialogs[id] = win;
    App* a = &app;
    connect(win, "destroy", [a, id] { a->dialogs.erase(id); });
    return win;
}

GtkWidget* twoColumnList(const std::vector<std::pair<std::string, std::string>>& rows, const char* c1, const char* c2) {
    GtkListStore* st = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    for (const auto& [a, b] : rows) gtk_list_store_insert_with_values(st, nullptr, -1, 0, a.c_str(), 1, b.c_str(), -1);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    g_object_unref(st);
    GtkCellRenderer* r0 = gtk_cell_renderer_text_new();
    g_object_set(r0, "family", "monospace", nullptr);
    GtkTreeViewColumn* col0 = gtk_tree_view_column_new_with_attributes(c1, r0, "text", 0, nullptr);
    gtk_tree_view_column_set_resizable(col0, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col0);
    GtkTreeViewColumn* col1 = gtk_tree_view_column_new_with_attributes(c2, gtk_cell_renderer_text_new(), "text", 1, nullptr);
    gtk_tree_view_column_set_expand(col1, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col1);
    return tv;
}

}  // namespace

void showProperties(App& app) {
    auto sel = app.selected();
    if (sel.empty()) return;
    const Track& t = *sel[0];
    GtkWidget* w = simpleWindow(app, "properties", baseName(t.path) + " Properties", 560, 520);
    GtkWidget* box = vbox(8, 12);
    std::vector<std::pair<std::string, std::string>> rows = {
        {"File", baseName(t.path)},
        {"Directory", dirName(t.path)},
        {"Size", fmtSize(t.fileSize) + " (" + std::to_string(t.fileSize) + " bytes)"},
        {"Modified", fmtTime(t.mtime, "%Y-%m-%d %H:%M:%S")},
        {"Format", t.info.format},
        {"Codec", t.info.codec},
        {"Bitrate", t.info.bitrate ? std::to_string(t.info.bitrate) + " kbit/s" + (t.info.vbr ? " (VBR)" : "") : ""},
        {"Sample rate", t.info.sampleRate ? std::to_string(t.info.sampleRate) + " Hz" : ""},
        {"Channels", std::to_string(t.info.channels) + (t.info.mode.empty() ? "" : " (" + t.info.mode + ")")},
        {"Bits per sample", t.info.bitsPerSample ? std::to_string(t.info.bitsPerSample) : ""},
        {"Length", fmtDuration(t.info.length) + " (" + std::to_string((long long)(t.info.length + 0.5)) + " s)"},
        {"Tags", t.tagTypes.empty() ? "none" : t.tagTypes},
        {"Fields", std::to_string(t.fields.list().size())},
        {"Pictures", std::to_string(t.pictures.size())},
    };
    if (!t.readOk) rows.push_back({"Error", t.error});
    GtkWidget* g = grid();
    for (size_t i = 0; i < rows.size(); i++) {
        GtkWidget* l = label(rows[i].first + ":", true);
        GtkWidget* v = label(rows[i].second);
        gtk_label_set_selectable(GTK_LABEL(v), TRUE);
        gtk_label_set_line_wrap(GTK_LABEL(v), TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(v), PANGO_WRAP_CHAR);
        gtk_grid_attach(GTK_GRID(g), l, 0, int(i), 1, 1);
        gtk_grid_attach(GTK_GRID(g), v, 1, int(i), 1, 1);
        gtk_widget_set_hexpand(v, TRUE);
    }
    gtk_box_pack_start(GTK_BOX(box), g, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Close", [w] { gtk_widget_destroy(w); })}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void showFind(App& app) {
    GtkWidget* w = simpleWindow(app, "find", "Find", 720, 460);
    GtkWidget* box = vbox(8, 12);
    GtkWidget* row = hbox(6);
    GtkWidget* text = comboEntry(app.settings.historyOf("find", {}), "");
    GtkWidget* strat = combo({"Contains", "Begins With", "Ends With", "Matches Word", "Matches Content", "Regular Expression"}, 0);
    GtkWidget* cs = check("_Case Sensitive", false);
    gtk_box_pack_start(GTK_BOX(row), text, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), strat, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), cs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    GtkListStore* st = gtk_list_store_new(4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    g_object_unref(st);
    const char* names[] = {"File", "Field", "Match"};
    for (int i = 0; i < 3; i++) {
        GtkCellRenderer* r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
        GtkTreeViewColumn* c = gtk_tree_view_column_new_with_attributes(names[i], r, "text", i, nullptr);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_expand(c, i != 1);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    gtk_box_pack_start(GTK_BOX(box), label("Result:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), scrolled(tv, 240), TRUE, TRUE, 0);
    GtkWidget* status = label("", true);
    gtk_box_pack_start(GTK_BOX(box), status, FALSE, FALSE, 0);
    App* a = &app;
    auto hits = std::make_shared<std::vector<int>>();
    auto find = [a, text, strat, cs, st, status, hits] {
        std::string q = comboEntryText(text);
        gtk_list_store_clear(st);
        hits->clear();
        if (q.empty()) return;
        a->settings.remember("find", q);
        int mode = comboIndex(strat);
        bool c = checked(cs);
        auto norm = [c](const std::string& s) { return c ? s : caseFold(s); };
        std::string nq = norm(q);
        auto match = [&](const std::string& v) {
            std::string nv = norm(v);
            switch (mode) {
            case 1: return startsWith(nv, nq);
            case 2: return endsWith(nv, nq);
            case 3: return regexMatch(v, "(?<![\\p{L}\\p{N}])" + std::string(g_regex_escape_string(q.c_str(), -1)) + "(?![\\p{L}\\p{N}])", !c);
            case 4: return nv == nq;
            case 5: return regexMatch(v, q, !c);
            default: return nv.find(nq) != std::string::npos;
            }
        };
        int matches = 0;
        for (int idx : a->view) {
            const Track& t = *a->tracks[size_t(idx)];
            bool any = false;
            auto test = [&](const std::string& field, const std::string& v) {
                if (!match(v)) return;
                matches++;
                any = true;
                gtk_list_store_insert_with_values(st, nullptr, -1, 0, baseName(t.path).c_str(), 1, field.c_str(), 2, v.c_str(), 3, idx, -1);
            };
            test("_FILENAME", baseName(t.path));
            for (const auto& f : t.fields.list())
                for (const auto& v : f.values) test(f.name, v);
            if (any) hits->push_back(idx);
        }
        std::string s = matches == 0 ? "No matches found." : "Found " + std::to_string(matches) + " matches in " + std::to_string(hits->size()) + " files.";
        gtk_label_set_text(GTK_LABEL(status), s.c_str());
    };
    connect(comboEntryEntry(text), "activate", find);
    g_signal_connect(tv, "row-activated", G_CALLBACK(+[](GtkTreeView* t, GtkTreePath* p, GtkTreeViewColumn*, gpointer d) {
                         GtkTreeIter it;
                         GtkTreeModel* m = gtk_tree_view_get_model(t);
                         if (!gtk_tree_model_get_iter(m, &it, p)) return;
                         int idx = -1;
                         gtk_tree_model_get(m, &it, 3, &idx, -1);
                         if (idx >= 0) static_cast<App*>(d)->select({idx});
                     }),
                     &app);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("Select _files", [a, hits] { a->select(*hits); }), button("_Find", find),
                                              button("Cl_ose", [w] { gtk_widget_destroy(w); })}),
                     FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
    gtk_widget_grab_focus(comboEntryEntry(text));
}

void showShortcuts(App& app) {
    GtkWidget* w = simpleWindow(app, "shortcuts", "Keyboard Shortcuts", 560, 620);
    GtkWidget* box = vbox(8, 12);
    std::vector<std::pair<std::string, std::string>> rows = {
        {"Ctrl+D", "Change directory"},       {"Ctrl+M", "Favorite directory"},     {"F5", "Refresh"},
        {"Ctrl+S", "Save tag"},               {"Ctrl+R", "Remove tag"},             {"Ctrl+T", "Read tag again"},
        {"Ctrl+Z / Ctrl+Y", "Undo / Redo"},   {"Ctrl+X / C / V", "Cut / copy / paste tags (text in input fields)"},
        {"Ctrl+Shift+C", "Copy as text"},     {"Ctrl+A / Ctrl+U", "Select all / unselect all"},
        {"Ctrl+Shift+A", "Invert selection"}, {"Ctrl+F", "Find"},                   {"F3", "Filter"},
        {"Alt+1", "Tag - Filename"},          {"Alt+2", "Filename - Tag"},          {"Alt+3", "Filename - Filename"},
        {"Alt+4", "Text file - Tag"},         {"Alt+5", "Tag - Tag"},               {"Alt+6", "Actions"},
        {"Alt+7", "Actions (Quick)"},         {"Ctrl+K", "Auto-numbering wizard"},  {"Alt+T", "Extended tags"},
        {"Ctrl+I", "Tag sources: MusicBrainz"}, {"Ctrl+Shift+I", "Tag sources: Discogs"},
        {"Ctrl+E", "Export"},                 {"Ctrl+P", "Playlist from all files"}, {"Ctrl+Shift+P", "Generate playlists"},
        {"Ctrl+Q", "Show / hide tag panel"},  {"Ctrl+O", "Options"},                {"F2", "Rename"},
        {"Delete", "Remove files from the list"}, {"Shift+Delete", "Move files to the trash"},
        {"Alt+Enter", "Properties"},          {"Enter (tag panel)", "Save tag"},    {"Double click", "Play"},
        {"Ctrl+W", "Exit"},
    };
    gtk_box_pack_start(GTK_BOX(box), scrolled(twoColumnList(rows, "Shortcut", "Action"), 400), TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Close", [w] { gtk_widget_destroy(w); })}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void showFunctionsHelp(App& app, GtkEntry* target) {
    GtkWidget* w = simpleWindow(app, "functions", "Scripting Functions", 760, 620);
    GtkWidget* box = vbox(8, 12);
    gtk_box_pack_start(GTK_BOX(box),
                       label("%field% inserts a tag field, %_name% an information field. Text in 'single quotes' is literal "
                             "('' is a quote). Multiple values are separated by \\\\.",
                             true),
                       FALSE, FALSE, 0);
    std::vector<std::pair<std::string, std::string>> rows;
    for (const auto& f : scriptFunctions()) rows.push_back({f.syntax, f.description});
    for (const auto& f : infoFields()) rows.push_back({f.syntax, f.description});
    GtkWidget* tv = twoColumnList(rows, "Syntax", "Description");
    gtk_box_pack_start(GTK_BOX(box), scrolled(tv, 420), TRUE, TRUE, 0);
    if (target) {
        gtk_box_pack_start(GTK_BOX(box), label("Double click inserts the entry into the format string.", true), FALSE, FALSE, 0);
        g_object_set_data(G_OBJECT(tv), "at-target", target);
        g_signal_connect(tv, "row-activated", G_CALLBACK(+[](GtkTreeView* t, GtkTreePath* p, GtkTreeViewColumn*, gpointer) {
                             auto* e = static_cast<GtkEntry*>(g_object_get_data(G_OBJECT(t), "at-target"));
                             GtkTreeIter it;
                             GtkTreeModel* m = gtk_tree_view_get_model(t);
                             if (!e || !gtk_tree_model_get_iter(m, &it, p)) return;
                             gchar* s = nullptr;
                             gtk_tree_model_get(m, &it, 0, &s, -1);
                             std::string ins = s ? s : "";
                             g_free(s);
                             if (ins[0] == '$') ins = ins.substr(0, ins.find('(') + 1);
                             gint pos = gtk_editable_get_position(GTK_EDITABLE(e));
                             gtk_editable_insert_text(GTK_EDITABLE(e), ins.c_str(), -1, &pos);
                             gtk_editable_set_position(GTK_EDITABLE(e), pos);
                         }),
                         nullptr);
    }
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Close", [w] { gtk_widget_destroy(w); })}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void showAbout(App& app) {
    GtkWidget* w = simpleWindow(app, "about", "About Audio Tagger", 460, 340);
    GtkWidget* box = vbox(8, 18);
    GtkWidget* img = gtk_image_new_from_icon_name("audio-tagger", GTK_ICON_SIZE_DIALOG);
    gtk_image_set_pixel_size(GTK_IMAGE(img), 96);
    gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 0);
    GtkWidget* name = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(name), ("<big><b>Audio Tagger " + std::string(appVersion()) + "</b></big>").c_str());
    gtk_box_pack_start(GTK_BOX(box), name, FALSE, FALSE, 0);
    GtkWidget* d = gtk_label_new("A universal tag editor for audio files: ID3v1, ID3v2.3/2.4, APEv2, Vorbis comments, MP4, "
                                 "WMA and more, with converters, actions, export templates and online tag sources.\n\n"
                                 "Independent program, not affiliated with Mp3tag. Licensed under the GNU GPL v3.\n"
                                 "Uses TagLib, GTK 3, GLib, gdk-pixbuf, libcurl and nlohmann-json.");
    gtk_label_set_line_wrap(GTK_LABEL(d), TRUE);
    gtk_label_set_justify(GTK_LABEL(d), GTK_JUSTIFY_CENTER);
    gtk_box_pack_start(GTK_BOX(box), d, FALSE, FALSE, 0);
    GtkWidget* link = gtk_link_button_new("https://github.com/TheElevatedOne/audio-tagger");
    gtk_box_pack_start(GTK_BOX(box), link, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Close", [w] { gtk_widget_destroy(w); })}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

}  // namespace atgui
