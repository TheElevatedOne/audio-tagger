// The tag panel (Ctrl+Q): directory switcher, one input per configured field and the cover art.
// With several files selected, differing values show "< keep >"; "< blank >" removes the field.
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>

#include "app.hpp"
#include "convert.hpp"
#include "cover.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

const char* kKeep = "< keep >";
const char* kBlank = "< blank >";

GtkWidget* fieldWidget(const TagPanelField& f) { return f.text ? f.text : f.combo; }

void setLabelDirty(TagPanelField& f) {
    GtkWidget* lbl = GTK_WIDGET(g_object_get_data(G_OBJECT(fieldWidget(f)), "at-label"));
    if (!lbl) return;
    gchar* esc = g_markup_escape_text(f.label.c_str(), -1);
    std::string m = f.dirty ? std::string("<b>") + esc + ": *</b>" : std::string(esc) + ":";
    g_free(esc);
    gtk_label_set_markup(GTK_LABEL(lbl), m.c_str());
}

GdkPixbuf* pixbufFromData(const std::string& data, int maxSize) {
    GdkPixbufLoader* l = gdk_pixbuf_loader_new();
    GError* e = nullptr;
    gdk_pixbuf_loader_write(l, reinterpret_cast<const guchar*>(data.data()), data.size(), &e);
    gdk_pixbuf_loader_close(l, e ? nullptr : &e);
    GdkPixbuf* pb = nullptr;
    if (!e) {
        pb = gdk_pixbuf_loader_get_pixbuf(l);
        if (pb) g_object_ref(pb);
    } else {
        g_error_free(e);
    }
    g_object_unref(l);
    if (!pb) return nullptr;
    int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
    if (w > maxSize || h > maxSize) {
        double s = double(maxSize) / std::max(w, h);
        GdkPixbuf* sc = gdk_pixbuf_scale_simple(pb, std::max(1, int(w * s)), std::max(1, int(h * s)), GDK_INTERP_BILINEAR);
        g_object_unref(pb);
        pb = sc;
    }
    return pb;
}

const Picture* frontCover(const Track& t) {
    for (const auto& p : t.pictures)
        if (p.type == 3) return &p;
    return t.pictures.empty() ? nullptr : &t.pictures[0];
}

void showCover(App& app, const Picture* pic, const std::string& text) {
    TagPanel& p = app.panel;
    if (!p.coverImage) return;
    if (pic) {
        GdkPixbuf* pb = pixbufFromData(pic->data, 220);
        if (pb) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(p.coverImage), pb);
            g_object_unref(pb);
        } else {
            gtk_image_set_from_icon_name(GTK_IMAGE(p.coverImage), "image-missing", GTK_ICON_SIZE_DIALOG);
        }
        int w = 0, h = 0;
        imageSize(pic->data, w, h);
        std::string info = text.empty() ? std::to_string(w) + "x" + std::to_string(h) + ", " + pictureExtension(*pic) + ", " +
                                              fmtSize((long long)pic->data.size()) + "\n" + pictureTypeName(pic->type)
                                        : text;
        gtk_label_set_text(GTK_LABEL(p.coverLabel), info.c_str());
    } else {
        gtk_image_set_from_icon_name(GTK_IMAGE(p.coverImage), "image-x-generic", GTK_ICON_SIZE_DIALOG);
        gtk_label_set_text(GTK_LABEL(p.coverLabel), text.c_str());
    }
}

void coverMenu(App& app, GdkEvent* ev) {
    App* a = &app;
    GtkWidget* m = gtk_menu_new();
    menuItem(m, "_Add cover...", [a] { doCoverAdd(*a); });
    menuItem(m, "_Extract cover...", [a] { doCoverExtract(*a); });
    menuItem(m, "_Remove cover", [a] { doCoverRemove(*a); });
    menuSeparator(m);
    menuItem(m, "_Copy cover", [a] { doCoverCopy(*a); });
    menuItem(m, "_Paste cover", [a] { doCoverPaste(*a); });
    gtk_widget_show_all(m);
    gtk_menu_popup_at_pointer(GTK_MENU(m), ev);
}

}  // namespace

void rebuildTagPanel(App& app) {
    TagPanel& p = app.panel;
    GList* ch = gtk_container_get_children(GTK_CONTAINER(p.fieldsBox));
    for (GList* c = ch; c; c = c->next) gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(ch);
    p.fields.clear();
    p.coverImage = p.coverLabel = p.coverFrame = nullptr;
    App* a = &app;
    // Fields flow through a 12-column grid: Full = 12, Large = 9, Medium = 6, Small = 4, Tiny = 3,
    // so short fields (Year, Track, Genre) share a row as in Mp3tag.
    GtkWidget* grid = nullptr;
    int row = 0, col = 0;
    auto newGrid = [&] {
        grid = gtk_grid_new();
        gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
        gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
        gtk_box_pack_start(GTK_BOX(p.fieldsBox), grid, FALSE, FALSE, 0);
        row = col = 0;
    };
    newGrid();
    for (const auto& pf : app.settings.panelFields) {
        if (pf.field == "_COVER") {
            GtkWidget* box = vbox(4);
            GtkWidget* lbl = label(pf.label + ":");
            gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "at-panel-label");
            gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
            GtkWidget* ev = gtk_event_box_new();
            p.coverImage = gtk_image_new_from_icon_name("image-x-generic", GTK_ICON_SIZE_DIALOG);
            gtk_widget_set_size_request(p.coverImage, 220, 220);
            gtk_container_add(GTK_CONTAINER(ev), p.coverImage);
            gtk_style_context_add_class(gtk_widget_get_style_context(ev), "at-cover");
            gtk_widget_set_tooltip_text(ev, "Right click: add, extract, remove, copy or paste the cover. Drop an image here to add it.");
            g_signal_connect(ev, "button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* e, gpointer d) -> gboolean {
                                 auto* ap = static_cast<App*>(d);
                                 if (e->type == GDK_2BUTTON_PRESS && e->button == 1) {
                                     doCoverAdd(*ap);
                                     return TRUE;
                                 }
                                 if (e->type == GDK_BUTTON_PRESS && e->button == 3) {
                                     coverMenu(*ap, reinterpret_cast<GdkEvent*>(e));
                                     return TRUE;
                                 }
                                 return FALSE;
                             }),
                             &app);
            // Drop an image file onto the cover.
            static GtkTargetEntry targets[] = {{const_cast<gchar*>("text/uri-list"), 0, 0}};
            gtk_drag_dest_set(ev, GTK_DEST_DEFAULT_ALL, targets, 1, GDK_ACTION_COPY);
            g_signal_connect(ev, "drag-data-received",
                             G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gint, gint, GtkSelectionData* data, guint, guint, gpointer d) {
                                 auto* ap = static_cast<App*>(d);
                                 gchar** uris = gtk_selection_data_get_uris(data);
                                 if (uris && uris[0]) {
                                     gchar* path = g_filename_from_uri(uris[0], nullptr, nullptr);
                                     if (path) {
                                         Picture pic;
                                         std::string err;
                                         if (loadPictureFile(path, pic, err)) {
                                             ap->panel.newCover = pic;
                                             ap->panel.hasNewCover = true;
                                             ap->panel.coverRemove = false;
                                             ap->panel.coverDirty = true;
                                             showCover(*ap, &ap->panel.newCover, "");
                                             gtk_label_set_text(GTK_LABEL(ap->panel.coverLabel), "New cover (save to write it)");
                                         }
                                         g_free(path);
                                     }
                                 }
                                 g_strfreev(uris);
                             }),
                             &app);
            gtk_box_pack_start(GTK_BOX(box), ev, FALSE, FALSE, 0);
            p.coverLabel = label("", true);
            gtk_label_set_justify(GTK_LABEL(p.coverLabel), GTK_JUSTIFY_LEFT);
            gtk_box_pack_start(GTK_BOX(box), p.coverLabel, FALSE, FALSE, 0);
            GtkWidget* btns = hbox(2);
            gtk_box_pack_start(GTK_BOX(btns), iconButton("list-add", "Add cover...", [a] { doCoverAdd(*a); }), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(btns), iconButton("document-save-as", "Extract cover...", [a] { doCoverExtract(*a); }), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(btns), iconButton("list-remove", "Remove cover", [a] { doCoverRemove(*a); }), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(box), btns, FALSE, FALSE, 0);
            p.coverFrame = box;
            gtk_box_pack_start(GTK_BOX(p.fieldsBox), box, FALSE, FALSE, 6);
            newGrid();
            continue;
        }
        TagPanelField f;
        f.label = pf.label;
        f.field = asciiUpper(pf.field);
        int span = panelFieldSpan(pf.size);
        if (col + span > 12) {
            col = 0;
            row++;
        }
        GtkWidget* cell = vbox(0);
        GtkWidget* lbl = label(pf.label + ":");
        gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "at-panel-label");
        gtk_box_pack_start(GTK_BOX(cell), lbl, FALSE, FALSE, 0);
        GtkWidget* input;
        if (pf.rows > 1) {
            f.text = textArea("");
            gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(f.text), FALSE);
            input = gtk_scrolled_window_new(nullptr, nullptr);
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(input), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(input), GTK_SHADOW_IN);
            gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(input), 18 * pf.rows);
            gtk_container_add(GTK_CONTAINER(input), f.text);
        } else {
            f.combo = comboEntry({}, "");
            GtkWidget* e = comboEntryEntry(f.combo);
            gtk_entry_set_width_chars(GTK_ENTRY(e), 1);
            // Enter in a field saves (as in Mp3tag).
            connect(e, "activate", [a] { doSave(*a); });
            input = f.combo;
        }
        GtkWidget* w = fieldWidget(f);
        g_object_set_data(G_OBJECT(w), "at-label", lbl);
        gtk_widget_set_tooltip_text(input, (pf.label + " (" + f.field + ")").c_str());
        gtk_box_pack_start(GTK_BOX(cell), input, TRUE, TRUE, 0);
        gtk_widget_set_hexpand(cell, TRUE);
        gtk_grid_attach(GTK_GRID(grid), cell, col, row, span, 1);
        col += span;
        p.fields.push_back(f);
    }
    // Connect change handlers after the vector is final (pointers stay valid).
    for (size_t i = 0; i < p.fields.size(); i++) {
        auto onChange = [a, i] {
            TagPanel& tp = a->panel;
            if (tp.updating || i >= tp.fields.size()) return;
            TagPanelField& f = tp.fields[i];
            bool d = panelFieldText(f) != f.initial;
            if (d != f.dirty) {
                f.dirty = d;
                setLabelDirty(f);
            }
        };
        if (p.fields[i].text)
            connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(p.fields[i].text)), "changed", onChange);
        else
            connect(comboEntryEntry(p.fields[i].combo), "changed", onChange);
    }
    gtk_widget_show_all(p.fieldsBox);
    if (p.coverFrame) gtk_widget_set_visible(p.coverFrame, app.settings.showCover);
    app.panelFromSelection();
}

GtkWidget* buildTagPanel(App& app) {
    TagPanel& p = app.panel;
    p.box = vbox(0);
    gtk_style_context_add_class(gtk_widget_get_style_context(p.box), "at-panel");
    GtkWidget* inner = vbox(2, 6);
    // Directory switcher
    GtkWidget* dirLbl = label("Directory:");
    gtk_style_context_add_class(gtk_widget_get_style_context(dirLbl), "at-panel-label");
    gtk_box_pack_start(GTK_BOX(inner), dirLbl, FALSE, FALSE, 0);
    GtkWidget* drow = hbox(2);
    p.dirCombo = comboEntry(app.settings.historyOf("dirs", {}), app.currentDir);
    gtk_entry_set_width_chars(GTK_ENTRY(comboEntryEntry(p.dirCombo)), 8);
    App* a = &app;
    connect(comboEntryEntry(p.dirCombo), "activate", [a] { a->loadDirectory(expandHome(comboEntryText(a->panel.dirCombo))); });
    g_signal_connect(p.dirCombo, "changed", G_CALLBACK(+[](GtkComboBox* c, gpointer d) {
                         auto* ap = static_cast<App*>(d);
                         if (ap->panel.updating || gtk_combo_box_get_active(c) < 0) return;
                         std::string dir = comboEntryText(ap->panel.dirCombo);
                         if (isDirectory(dir) && dir != ap->currentDir) ap->loadDirectory(dir);
                     }),
                     &app);
    gtk_box_pack_start(GTK_BOX(drow), p.dirCombo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(drow), iconButton("go-up", "Up one directory", [a] {
                           if (!a->currentDir.empty() && a->currentDir != "/") a->loadDirectory(dirName(a->currentDir));
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(drow), iconButton("document-open", "Change directory (Ctrl+D)", [a] { doChangeDir(*a); }), FALSE,
                       FALSE, 0);
    gtk_box_pack_start(GTK_BOX(inner), drow, FALSE, FALSE, 0);
    app.recurseToggle = check("Subdirectories", app.settings.subdirectories);
    onToggled(app.recurseToggle, [a] {
        bool on = checked(a->recurseToggle);
        if (on == a->settings.subdirectories) return;
        a->settings.subdirectories = on;
        if (!a->currentDir.empty()) a->loadDirectory(a->currentDir);
    });
    gtk_box_pack_start(GTK_BOX(inner), app.recurseToggle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(inner), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);
    p.fieldsBox = vbox(1);
    gtk_box_pack_start(GTK_BOX(inner), p.fieldsBox, FALSE, FALSE, 0);
    GtkWidget* sw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), inner);
    gtk_box_pack_start(GTK_BOX(p.box), sw, TRUE, TRUE, 0);
    gtk_widget_set_size_request(p.box, 200, -1);
    rebuildTagPanel(app);
    return p.box;
}

std::string panelFieldText(const TagPanelField& f) { return f.text ? textAreaText(f.text) : comboEntryText(f.combo); }

bool App::panelDirty() const {
    if (panel.coverDirty) return true;
    for (const auto& f : panel.fields)
        if (f.dirty) return true;
    return false;
}

bool App::maybeSavePanel() {
    if (!panelDirty() || panel.tracks.empty()) return true;
    if (settings.autosaveOnSelect) return savePanel(*this) || true;
    if (!settings.confirmUnsaved) return true;
    int r = askYesNoCancel(GTK_WINDOW(window), "Do you want to save the changes?");
    if (r < 0) return false;
    if (r == 1) savePanel(*this);
    return true;
}

void App::panelFromSelection() {
    TagPanel& p = panel;
    std::vector<int> sel = selectedIndices();
    if (sel != p.tracks && panelDirty() && !p.tracks.empty()) {
        // The user moved on with unsaved panel edits.
        bool save = settings.autosaveOnSelect;
        if (!save && settings.confirmUnsaved && !gOffscreen) {
            selectionUpdating = true;
            save = askYesNoCancel(GTK_WINDOW(window), "Do you want to save the changes?") == 1;
            selectionUpdating = false;
        }
        if (save) {
            std::vector<int> keep = sel;
            savePanel(*this);
            sel = keep;
        }
    }
    p.tracks = sel;
    p.updating = true;
    p.coverDirty = p.coverRemove = p.hasNewCover = false;
    std::vector<const Track*> ts;
    for (int i : sel) ts.push_back(tracks[size_t(i)].get());
    for (auto& f : p.fields) {
        std::vector<std::string> vals;
        bool same = true;
        std::string first;
        for (size_t k = 0; k < ts.size(); k++) {
            std::string v = f.field == "_FILENAME" ? stem(ts[k]->path) : ts[k]->fields.get(f.field);
            if (k == 0) first = v;
            else if (v != first) same = false;
            if (!v.empty() && std::find(vals.begin(), vals.end(), v) == vals.end() && vals.size() < 100) vals.push_back(v);
        }
        std::string text = ts.empty() ? "" : same ? first : kKeep;
        std::vector<std::string> items;
        if (!ts.empty()) {
            items.push_back(kKeep);
            items.push_back(kBlank);
        }
        std::sort(vals.begin(), vals.end(), [](const std::string& x, const std::string& y) { return naturalCompare(x, y) < 0; });
        for (const auto& v : vals) items.push_back(v);
        if (f.field == "GENRE") {
            std::vector<std::string> genres = settings.userGenres;
            if (!settings.onlyUserGenres)
                for (const auto& g : standardGenres())
                    if (std::find(genres.begin(), genres.end(), g) == genres.end()) genres.push_back(g);
            for (const auto& g : genres)
                if (std::find(items.begin(), items.end(), g) == items.end()) items.push_back(g);
        }
        if (f.field == "_FILENAME" && ts.size() > 1 && !same) {
            // Several files: a format string renames each of them.
            items.push_back("%artist% - %title%");
            items.push_back("$num(%track%,2) %title%");
        }
        if (f.text)
            textAreaSet(f.text, text);
        else
            comboEntrySet(f.combo, items, text);
        f.initial = text;
        f.dirty = false;
        setLabelDirty(f);
        gtk_widget_set_sensitive(fieldWidget(f), !ts.empty());
    }
    // Cover
    if (p.coverImage) {
        if (ts.empty()) {
            showCover(*this, nullptr, "");
        } else {
            const Picture* c0 = frontCover(*ts[0]);
            bool same = true;
            for (size_t k = 1; k < ts.size() && same; k++) {
                const Picture* ck = frontCover(*ts[k]);
                same = (c0 == nullptr) == (ck == nullptr) && (!c0 || c0->data == ck->data);
            }
            if (!same)
                showCover(*this, nullptr, "Cover varies");
            else if (!c0)
                showCover(*this, nullptr, "No cover");
            else {
                std::string extra;
                if (ts.size() == 1 && ts[0]->pictures.size() > 1) {
                    int w = 0, h = 0;
                    imageSize(c0->data, w, h);
                    extra = std::to_string(w) + "x" + std::to_string(h) + ", " + pictureExtension(*c0) + ", " +
                            fmtSize((long long)c0->data.size()) + "\n" + pictureTypeName(c0->type) + " (+" +
                            std::to_string(ts[0]->pictures.size() - 1) + " more)";
                }
                showCover(*this, c0, extra);
            }
        }
    }
    p.updating = false;
}

bool savePanel(App& app) {
    TagPanel& p = app.panel;
    std::vector<Track*> ts;
    for (int i : p.tracks)
        if (i >= 0 && size_t(i) < app.tracks.size()) ts.push_back(app.tracks[size_t(i)].get());
    if (ts.empty()) return false;
    UndoStep step = app.beginStep("Save tag", ts);
    std::vector<std::string> errors;
    std::vector<std::pair<Track*, std::string>> renames;
    int written = 0;
    for (size_t k = 0; k < ts.size(); k++) {
        Track* t = ts[k];
        for (const auto& f : p.fields) {
            if (!f.dirty) continue;
            std::string text = panelFieldText(f);
            if (text == kKeep) continue;
            if (f.field == "_FILENAME") {
                if (text == kBlank || trim(text).empty()) continue;
                std::string to;
                if (text.find('%') != std::string::npos || text.find('$') != std::string::npos) {
                    to = formatFilename(*t, text, app.settings.rename, int(k + 1), int(ts.size()));
                } else {
                    std::string ext = extension(t->path);
                    std::string base = trim(text);
                    if (ts.size() > 1) base += " (" + std::to_string(k + 1) + ")";
                    to = joinPath(dirName(t->path), sanitizeFilenamePart(base, app.settings.rename.windowsSafe,
                                                                         app.settings.rename.invalidReplacement) +
                                                        (ext.empty() ? "" : "." + ext));
                }
                if (!to.empty() && to != t->path) renames.push_back({t, to});
                continue;
            }
            if (text == kBlank)
                t->fields.remove(f.field);
            else
                t->fields.set(f.field, text);
        }
        if (p.coverDirty) {
            if (p.coverRemove) {
                t->pictures.clear();
            } else if (p.hasNewCover) {
                t->pictures.erase(std::remove_if(t->pictures.begin(), t->pictures.end(),
                                                 [&](const Picture& x) { return x.type == p.newCover.type; }),
                                  t->pictures.end());
                t->pictures.insert(t->pictures.begin(), p.newCover);
            }
        }
        if (t->fields != t->savedFields || !(t->pictures == t->savedPictures)) {
            if (ts.size() > 20) app.progress("Writing tag data", k + 1, ts.size());
            std::string err;
            if (writeTrack(*t, app.settings.write, err))
                written++;
            else {
                errors.push_back(err);
                t->fields = t->savedFields;
                t->pictures = t->savedPictures;
            }
        }
        t->dirty = false;
    }
    int renamed = 0;
    for (auto& [t, to] : renames) {
        std::string err;
        if (renameFile(t->path, to, err)) {
            t->path = to;
            renamed++;
        } else {
            errors.push_back(err);
        }
    }
    app.commitStep(std::move(step), ts);
    for (auto& f : p.fields) f.dirty = false;
    p.coverDirty = false;
    app.refreshTracks(ts);
    std::vector<int> keep = p.tracks;
    std::string msg = "Saved tag in " + std::to_string(written) + " of " + std::to_string(ts.size()) + " files.";
    if (renamed) msg += " Renamed " + std::to_string(renamed) + ".";
    app.showErrors(errors, msg);
    p.tracks.clear();
    app.panelFromSelection();
    return errors.empty();
}

}  // namespace atgui
