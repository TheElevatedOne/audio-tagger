// Extended Tags (Alt+T): every field of the selected files (one row per value) and the embedded
// pictures with their type and description.
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>
#include <set>

#include "app.hpp"
#include "cover.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

const char* kKeep = "< keep >";

struct ExtState {
    std::vector<Track*> tracks;
    std::vector<std::pair<std::string, std::string>> rows;  // field, value
    std::set<std::string> removed;                          // fields deleted by the user (multi-select)
    std::vector<Picture> pictures;
    bool picsEdited = false;
    bool picsVary = false;
    GtkListStore* store = nullptr;
    GtkListStore* picStore = nullptr;
    GtkWidget* tv = nullptr;
    GtkWidget* pv = nullptr;
    GtkWidget* picImage = nullptr;
    GtkWidget* picType = nullptr;
    GtkWidget* picDesc = nullptr;
    GtkWidget* picInfo = nullptr;
    bool updating = false;
};

void fillRows(ExtState& s) {
    gtk_list_store_clear(s.store);
    for (const auto& [f, v] : s.rows) {
        std::string shown = replaceAll(v, "\n", " ¶ ");
        gtk_list_store_insert_with_values(s.store, nullptr, -1, 0, f.c_str(), 1, shown.c_str(), -1);
    }
}

void fillPics(ExtState& s) {
    gtk_list_store_clear(s.picStore);
    if (s.picsVary && !s.picsEdited) {
        gtk_list_store_insert_with_values(s.picStore, nullptr, -1, 0, "(covers vary between the files)", -1);
        return;
    }
    for (const auto& p : s.pictures) {
        int w = 0, h = 0;
        imageSize(p.data, w, h);
        std::string t = pictureTypeName(p.type) + " - " + std::to_string(w) + "x" + std::to_string(h) + ", " + pictureExtension(p) +
                        ", " + fmtSize((long long)p.data.size()) + (p.description.empty() ? "" : " - " + p.description);
        gtk_list_store_insert_with_values(s.picStore, nullptr, -1, 0, t.c_str(), -1);
    }
}

int selectedRow(GtkWidget* tv) {
    GtkTreeModel* m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return -1;
    GtkTreePath* p = gtk_tree_model_get_path(m, &it);
    int i = gtk_tree_path_get_indices(p)[0];
    gtk_tree_path_free(p);
    return i;
}

void selectRow(GtkWidget* tv, int i) {
    if (i < 0) return;
    GtkTreePath* p = gtk_tree_path_new_from_indices(i, -1);
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), p);
    gtk_tree_path_free(p);
}

void showPic(ExtState& s) {
    int i = selectedRow(s.pv);
    s.updating = true;
    if (i < 0 || size_t(i) >= s.pictures.size() || (s.picsVary && !s.picsEdited)) {
        gtk_image_set_from_icon_name(GTK_IMAGE(s.picImage), "image-x-generic", GTK_ICON_SIZE_DIALOG);
        gtk_entry_set_text(GTK_ENTRY(s.picDesc), "");
        gtk_label_set_text(GTK_LABEL(s.picInfo), "");
        gtk_widget_set_sensitive(s.picType, FALSE);
        gtk_widget_set_sensitive(s.picDesc, FALSE);
    } else {
        const Picture& p = s.pictures[size_t(i)];
        GdkPixbufLoader* l = gdk_pixbuf_loader_new();
        gdk_pixbuf_loader_write(l, reinterpret_cast<const guchar*>(p.data.data()), p.data.size(), nullptr);
        gdk_pixbuf_loader_close(l, nullptr);
        GdkPixbuf* pb = gdk_pixbuf_loader_get_pixbuf(l);
        if (pb) {
            int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
            double sc = 180.0 / std::max(1, std::max(w, h));
            GdkPixbuf* sm = gdk_pixbuf_scale_simple(pb, std::max(1, int(w * sc)), std::max(1, int(h * sc)), GDK_INTERP_BILINEAR);
            gtk_image_set_from_pixbuf(GTK_IMAGE(s.picImage), sm);
            g_object_unref(sm);
        }
        g_object_unref(l);
        gtk_combo_box_set_active(GTK_COMBO_BOX(s.picType), p.type);
        gtk_entry_set_text(GTK_ENTRY(s.picDesc), p.description.c_str());
        gtk_label_set_text(GTK_LABEL(s.picInfo), p.mime.c_str());
        gtk_widget_set_sensitive(s.picType, TRUE);
        gtk_widget_set_sensitive(s.picDesc, TRUE);
    }
    s.updating = false;
}

bool editValue(GtkWindow* parent, const std::string& title, std::string& field, std::string& value, bool fieldEditable) {
    auto& th = testHooks();
    if (th.active) {
        if (th.textAnswers.size() < 2) return false;
        field = th.textAnswers[0];
        value = th.textAnswers[1];
        th.textAnswers.erase(th.textAnswers.begin(), th.textAnswers.begin() + 2);
        return true;
    }
    GtkWidget* d = gtk_dialog_new_with_buttons(title.c_str(), parent, GTK_DIALOG_MODAL, "_Cancel", GTK_RESPONSE_CANCEL, "_OK",
                                               GTK_RESPONSE_OK, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_set_spacing(GTK_BOX(box), 6);
    gtk_box_pack_start(GTK_BOX(box), label("Field:"), FALSE, FALSE, 0);
    GtkWidget* fe = comboEntry({"TITLE", "ARTIST", "ALBUM", "ALBUMARTIST", "YEAR", "TRACK", "TOTALTRACKS", "DISCNUMBER", "TOTALDISCS",
                                "GENRE", "COMMENT", "COMPOSER", "LYRICIST", "CONDUCTOR", "PUBLISHER", "COPYRIGHT", "BPM", "ISRC",
                                "UNSYNCEDLYRICS", "ORIGYEAR", "MOOD", "RATING"},
                               field);
    gtk_widget_set_sensitive(fe, fieldEditable);
    gtk_box_pack_start(GTK_BOX(box), fe, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), label("Value:"), FALSE, FALSE, 0);
    GtkWidget* ve = textArea(value);
    gtk_box_pack_start(GTK_BOX(box), scrolled(ve, 140), TRUE, TRUE, 0);
    gtk_window_set_default_size(GTK_WINDOW(d), 460, 300);
    gtk_widget_show_all(d);
    gtk_widget_grab_focus(ve);
    bool ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    if (ok) {
        field = asciiUpper(trim(comboEntryText(fe)));
        value = textAreaText(ve);
    }
    gtk_widget_destroy(d);
    return ok && !field.empty();
}

}  // namespace

void showExtendedTags(App& app) {
    auto ts = app.selected();
    if (ts.empty()) {
        app.setStatus("Please select one or more files first.");
        return;
    }
    if (!app.maybeSavePanel()) return;
    auto s = std::make_shared<ExtState>();
    s->tracks = ts;
    // Rows: one per value for a single file; one per field with < keep > when the files differ.
    if (ts.size() == 1) {
        for (const auto& f : ts[0]->fields.list())
            for (const auto& v : f.values) s->rows.push_back({f.name, v});
        s->pictures = ts[0]->pictures;
    } else {
        std::vector<std::string> names;
        for (auto* t : ts)
            for (const auto& f : t->fields.list())
                if (std::find(names.begin(), names.end(), f.name) == names.end()) names.push_back(f.name);
        for (const auto& n : names) {
            std::string v0 = ts[0]->fields.get(n);
            bool same = true;
            for (auto* t : ts) same &= t->fields.has(n) && t->fields.get(n) == v0;
            s->rows.push_back({n, same ? v0 : kKeep});
        }
        s->pictures = ts[0]->pictures;
        for (auto* t : ts) s->picsVary |= !(t->pictures == ts[0]->pictures);
    }
    std::string title = ts.size() == 1 ? "Extended Tags - " + baseName(ts[0]->path) : "Extended Tags - " + std::to_string(ts.size()) + " files";
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), title, 900, 540);
    app.dialogs["extended-tags"] = w;
    App* a = &app;
    connect(w, "destroy", [a] { a->dialogs.erase("extended-tags"); });
    GtkWidget* box = vbox(8, 12);
    GtkWidget* body = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    // Fields
    s->store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    s->tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->store));
    g_object_unref(s->store);
    GtkCellRenderer* r1 = gtk_cell_renderer_text_new();
    GtkTreeViewColumn* c1 = gtk_tree_view_column_new_with_attributes("Field", r1, "text", 0, nullptr);
    gtk_tree_view_column_set_resizable(c1, TRUE);
    gtk_tree_view_column_set_min_width(c1, 160);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->tv), c1);
    GtkCellRenderer* r2 = gtk_cell_renderer_text_new();
    g_object_set(r2, "editable", TRUE, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
    g_signal_connect(r2, "edited", G_CALLBACK(+[](GtkCellRendererText*, gchar* path, gchar* text, gpointer d) {
                         auto* st = static_cast<ExtState*>(d);
                         int i = std::atoi(path);
                         if (i < 0 || size_t(i) >= st->rows.size()) return;
                         st->rows[size_t(i)].second = text;
                         fillRows(*st);
                         selectRow(st->tv, i);
                     }),
                     s.get());
    GtkTreeViewColumn* c2 = gtk_tree_view_column_new_with_attributes("Value", r2, "text", 1, nullptr);
    gtk_tree_view_column_set_expand(c2, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->tv), c2);
    fillRows(*s);
    GtkWidget* left = vbox(6);
    gtk_box_pack_start(GTK_BOX(left), scrolled(s->tv, 300), TRUE, TRUE, 0);
    GtkWindow* self = GTK_WINDOW(w);
    auto addF = [s, self] {
        std::string f, v;
        if (!editValue(self, "Add field", f, v, true)) return;
        s->rows.push_back({f, v});
        s->removed.erase(f);
        fillRows(*s);
        selectRow(s->tv, int(s->rows.size()) - 1);
    };
    auto editF = [s, self] {
        int i = selectedRow(s->tv);
        if (i < 0) return;
        std::string f = s->rows[size_t(i)].first, v = s->rows[size_t(i)].second;
        if (!editValue(self, "Edit field", f, v, true)) return;
        s->rows[size_t(i)] = {f, v};
        fillRows(*s);
        selectRow(s->tv, i);
    };
    auto delF = [s] {
        int i = selectedRow(s->tv);
        if (i < 0) return;
        std::string name = s->rows[size_t(i)].first;
        s->rows.erase(s->rows.begin() + i);
        bool still = false;
        for (const auto& r : s->rows) still |= r.first == name;
        if (!still) s->removed.insert(name);
        fillRows(*s);
        selectRow(s->tv, std::min(i, int(s->rows.size()) - 1));
    };
    g_object_set_data(G_OBJECT(w), "at-state", s.get());
    GtkWidget* fb = hbox(4);
    gtk_box_pack_start(GTK_BOX(fb), button("_Add field...", addF), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fb), button("_Edit field...", editF), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fb), button("_Remove field", delF), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fb), button("Remove a_ll fields", [s, self] {
                           if (!confirm(self, "Are you sure that you want to remove all fields from the list?")) return;
                           for (const auto& r : s->rows) s->removed.insert(r.first);
                           s->rows.clear();
                           fillRows(*s);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), fb, FALSE, FALSE, 0);
    gtk_paned_pack1(GTK_PANED(body), left, TRUE, FALSE);
    // Pictures
    GtkWidget* right = vbox(6);
    gtk_widget_set_size_request(right, 280, -1);
    s->picStore = gtk_list_store_new(1, G_TYPE_STRING);
    s->pv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->picStore));
    g_object_unref(s->picStore);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->pv), gtk_tree_view_column_new_with_attributes("Pictures", gtk_cell_renderer_text_new(),
                                                                                               "text", 0, nullptr));
    fillPics(*s);
    gtk_box_pack_start(GTK_BOX(right), scrolled(s->pv, 100), TRUE, TRUE, 0);
    s->picImage = gtk_image_new_from_icon_name("image-x-generic", GTK_ICON_SIZE_DIALOG);
    gtk_widget_set_size_request(s->picImage, 180, 180);
    gtk_box_pack_start(GTK_BOX(right), s->picImage, FALSE, FALSE, 0);
    s->picInfo = label("", true);
    gtk_box_pack_start(GTK_BOX(right), s->picInfo, FALSE, FALSE, 0);
    GtkWidget* pg = grid();
    s->picType = combo(pictureTypeNames(), 3);
    s->picDesc = entry("");
    gridRow(pg, 0, "Type:", s->picType);
    gridRow(pg, 1, "Description:", s->picDesc);
    gtk_box_pack_start(GTK_BOX(right), pg, FALSE, FALSE, 0);
    onChanged(s->picType, [s] {
        int i = selectedRow(s->pv);
        if (s->updating || i < 0 || size_t(i) >= s->pictures.size()) return;
        s->pictures[size_t(i)].type = std::max(0, comboIndex(s->picType));
        s->picsEdited = true;
        fillPics(*s);
        selectRow(s->pv, i);
    });
    onChanged(s->picDesc, [s] {
        int i = selectedRow(s->pv);
        if (s->updating || i < 0 || size_t(i) >= s->pictures.size()) return;
        s->pictures[size_t(i)].description = entryText(s->picDesc);
        s->picsEdited = true;
    });
    connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->pv)), "changed", [s] { showPic(*s); });
    GtkWidget* pb = hbox(4);
    gtk_box_pack_start(GTK_BOX(pb), iconButton("list-add", "Add cover...", [a, s, self] {
                           std::string last = dirName(s->tracks[0]->path);
                           std::string path = chooseFile(self, false, "Add cover", {{"Images", {"*.jpg", "*.jpeg", "*.png", "*.gif", "*.bmp", "*.webp"}}}, "", last);
                           if (path.empty()) return;
                           Picture p;
                           std::string err;
                           if (!loadPictureFile(path, p, err)) {
                               errorDialog(self, err);
                               return;
                           }
                           if (s->picsVary && !s->picsEdited) s->pictures.clear();
                           p.type = s->pictures.empty() ? 3 : 0;
                           s->pictures.push_back(p);
                           s->picsEdited = true;
                           fillPics(*s);
                           selectRow(s->pv, int(s->pictures.size()) - 1);
                           (void)a;
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), iconButton("list-remove", "Remove cover", [s] {
                           int i = selectedRow(s->pv);
                           if (s->picsVary && !s->picsEdited) {
                               s->pictures.clear();
                               s->picsEdited = true;
                           } else if (i >= 0 && size_t(i) < s->pictures.size()) {
                               s->pictures.erase(s->pictures.begin() + i);
                               s->picsEdited = true;
                           }
                           fillPics(*s);
                           selectRow(s->pv, std::min(i, int(s->pictures.size()) - 1));
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), iconButton("document-save-as", "Extract cover...", [a, s, self] {
                           int i = selectedRow(s->pv);
                           if (i < 0 || size_t(i) >= s->pictures.size()) return;
                           const Picture& p = s->pictures[size_t(i)];
                           std::string last = dirName(s->tracks[0]->path);
                           std::string path = chooseFile(self, true, "Extract cover", {{"Images", {"*." + pictureExtension(p)}}},
                                                         a->settings.coverFilename + "." + pictureExtension(p), last);
                           if (!path.empty() && !writeFile(path, p.data)) errorDialog(self, "Cannot write " + path);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), iconButton("go-up", "Move up", [s] {
                           int i = selectedRow(s->pv);
                           if (i <= 0 || size_t(i) >= s->pictures.size()) return;
                           std::swap(s->pictures[size_t(i)], s->pictures[size_t(i - 1)]);
                           s->picsEdited = true;
                           fillPics(*s);
                           selectRow(s->pv, i - 1);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), pb, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(body), right, FALSE, FALSE);
    gtk_paned_set_position(GTK_PANED(body), 580);
    gtk_box_pack_start(GTK_BOX(box), body, TRUE, TRUE, 0);
    GtkWidget* ok = button("_OK", [a, w, s] {
        for (auto* t : s->tracks) {
            Fields nf;
            if (s->tracks.size() == 1) {
                for (const auto& [f, v] : s->rows) nf.add(f, v);
            } else {
                nf = t->fields;
                for (const auto& r : s->removed) nf.remove(r);
                // Fields that appear in several rows were added as extra values.
                std::set<std::string> seen;
                for (const auto& [f, v] : s->rows) {
                    if (v == kKeep) continue;
                    if (!seen.count(f)) {
                        nf.set(f, v);
                        seen.insert(f);
                    } else {
                        nf.add(f, v);
                    }
                }
            }
            t->fields = nf;
            if (s->picsEdited || s->tracks.size() == 1) t->pictures = s->pictures;
        }
        gtk_widget_destroy(w);
        a->writeTracks(s->tracks, "Extended tags");
        a->panelFromSelection();
    });
    gtk_box_pack_end(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    // Keep the state alive as long as the window.
    auto* keep = new std::shared_ptr<ExtState>(s);
    g_object_set_data_full(G_OBJECT(w), "at-state-keep", keep, [](gpointer p) { delete static_cast<std::shared_ptr<ExtState>*>(p); });
    gtk_widget_show_all(w);
    if (!s->pictures.empty()) selectRow(s->pv, 0);
}

}  // namespace atgui
