// Convert menu: Tag - Filename (Alt+1), Filename - Tag (Alt+2), Filename - Filename (Alt+3),
// Text file - Tag (Alt+4), Tag - Tag (Alt+5), and the auto-numbering wizard (Ctrl+K).
#include <memory>
#include <algorithm>

#include "replaygain.hpp"
#include "app.hpp"
#include "convert.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

const std::vector<std::string> kCommonFields = {"TITLE",   "ARTIST",      "ALBUM",    "YEAR",        "TRACK",
                                                "GENRE",   "COMMENT",     "ALBUMARTIST", "COMPOSER", "DISCNUMBER",
                                                "TOTALTRACKS", "TOTALDISCS", "PUBLISHER", "BPM",     "LYRICIST",
                                                "CONDUCTOR", "ORIGYEAR",  "UNSYNCEDLYRICS", "ISRC",   "_FILENAME"};

struct ConvertDialog {
    GtkWidget* win = nullptr;
    GtkWidget* box = nullptr;
    GtkListStore* preview = nullptr;
    GtkWidget* previewLabel = nullptr;
};

GtkWidget* previewView(GtkListStore* store, const char* c1, const char* c2) {
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    const char* names[] = {c1, c2};
    for (int i = 0; i < 2; i++) {
        GtkCellRenderer* r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, nullptr);
        GtkTreeViewColumn* c = gtk_tree_view_column_new_with_attributes(names[i], r, "text", i, nullptr);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    return tv;
}

ConvertDialog makeDialog(App& app, const std::string& id, const std::string& title, int h = 460) {
    ConvertDialog d;
    d.win = dialogWindow(GTK_WINDOW(app.window), title, 760, h);
    app.dialogs[id] = d.win;
    App* a = &app;
    std::string idc = id;
    connect(d.win, "destroy", [a, idc] { a->dialogs.erase(idc); });
    d.box = vbox(6, 12);
    gtk_container_add(GTK_CONTAINER(d.win), d.box);
    d.preview = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    return d;
}

void addPreview(ConvertDialog& d, const char* c1, const char* c2) {
    d.previewLabel = label("Preview:");
    gtk_box_pack_start(GTK_BOX(d.box), d.previewLabel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d.box), scrolled(previewView(d.preview, c1, c2), 200), TRUE, TRUE, 0);
    g_object_unref(d.preview);
}

void addButtons(ConvertDialog& d, std::function<void()> ok) {
    GtkWidget* w = d.win;
    GtkWidget* okB = button("_OK", [w, ok] {
        ok();
        gtk_widget_destroy(w);
    });
    gtk_widget_set_can_default(okB, TRUE);
    gtk_box_pack_end(GTK_BOX(d.box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), okB}), FALSE, FALSE, 0);
    gtk_widget_show_all(d.win);
    gtk_window_set_default(GTK_WINDOW(w), okB);
}

void setPreview(ConvertDialog& d, const std::vector<std::pair<std::string, std::string>>& rows, size_t total) {
    gtk_list_store_clear(d.preview);
    for (const auto& [a, b] : rows) gtk_list_store_insert_with_values(d.preview, nullptr, -1, 0, a.c_str(), 1, b.c_str(), -1);
    std::string l = "Preview (" + std::to_string(total) + " files" + (rows.size() < total ? ", first " + std::to_string(rows.size()) : "") + "):";
    gtk_label_set_text(GTK_LABEL(d.previewLabel), l.c_str());
}

GtkWidget* formatRow(App& app, ConvertDialog& d, const std::string& caption, GtkWidget* combo) {
    gtk_box_pack_start(GTK_BOX(d.box), label(caption), FALSE, FALSE, 0);
    GtkWidget* row = hbox(4);
    gtk_box_pack_start(GTK_BOX(row), combo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), formatHelpButton(app, combo), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d.box), row, FALSE, FALSE, 0);
    gtk_entry_set_activates_default(GTK_ENTRY(comboEntryEntry(combo)), TRUE);
    return row;
}

std::vector<Track*> targets(App& app) { return app.selectedOrAll(); }

std::string shortPath(const std::string& path, const std::string& base) {
    if (startsWith(path, base + "/")) return path.substr(base.size() + 1);
    return path;
}

// Shared run for operations that change tags and/or rename (one undo step).
void runChange(App& app, const std::string& name, const std::vector<Track*>& ts,
               const std::function<std::string(Track&, int)>& change) {
    if (!app.maybeSavePanel()) return;
    UndoStep step = app.beginStep(name, ts);
    std::vector<std::string> errors;
    int tagsWritten = 0, renamed = 0;
    for (size_t i = 0; i < ts.size(); i++) {
        Track& t = *ts[i];
        std::string newPath = change(t, int(i));
        if (t.fields != t.savedFields || !(t.pictures == t.savedPictures)) {
            std::string err;
            if (writeTrack(t, app.settings.write, err))
                tagsWritten++;
            else {
                errors.push_back(err);
                t.fields = t.savedFields;
            }
        }
        if (!newPath.empty() && newPath != t.path) {
            std::string err;
            if (renameFile(t.path, newPath, err)) {
                t.path = newPath;
                renamed++;
            } else {
                errors.push_back(err);
            }
        }
        if (ts.size() > 20) app.progress(name, i + 1, ts.size());
    }
    app.commitStep(std::move(step), ts);
    app.refreshTracks(ts);
    app.panelFromSelection();
    std::string msg = name + ": ";
    if (renamed || tagsWritten == 0) msg += std::to_string(renamed) + " of " + std::to_string(ts.size()) + " files renamed";
    if (tagsWritten) msg += std::string(renamed ? ", " : "") + "tags written to " + std::to_string(tagsWritten) + " of " + std::to_string(ts.size()) + " files";
    app.showErrors(errors, msg + ".");
}

}  // namespace

// ---------------------------------------------------------------------------------------------

GtkWidget* formatHelpButton(App& app, GtkWidget* target) {
    GtkWidget* b = gtk_menu_button_new();
    gtk_button_set_image(GTK_BUTTON(b), gtk_image_new_from_icon_name("insert-text", GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(b, "Insert a field, information field or function");
    GtkWidget* m = gtk_menu_new();
    GtkWidget* entry = GTK_IS_COMBO_BOX(target) ? comboEntryEntry(target) : target;
    auto insert = [entry](const std::string& s) {
        gint pos = gtk_editable_get_position(GTK_EDITABLE(entry));
        gtk_editable_insert_text(GTK_EDITABLE(entry), s.c_str(), -1, &pos);
        gtk_editable_set_position(GTK_EDITABLE(entry), pos);
        gtk_widget_grab_focus(entry);
    };
    GtkWidget* fm = subMenu(m, "_Fields");
    for (const auto& f : kCommonFields) {
        if (f[0] == '_') continue;
        std::string ins = "%" + asciiLower(f) + "%";
        menuItem(fm, ins, [insert, ins] { insert(ins); });
    }
    GtkWidget* im = subMenu(m, "_Information fields");
    for (const auto& f : infoFields()) {
        std::string ins = f.syntax;
        menuItem(im, std::string(f.syntax) + "  " + f.description, [insert, ins] { insert(ins); });
    }
    GtkWidget* fn = subMenu(m, "F_unctions");
    for (const auto& f : scriptFunctions()) {
        std::string s = f.syntax;
        std::string ins = s.substr(0, s.find('(') + 1);
        GtkWidget* it = menuItem(fn, s, [insert, ins] { insert(ins); });
        gtk_widget_set_tooltip_text(it, f.description);
    }
    menuSeparator(m);
    App* a = &app;
    menuItem(m, "Function _reference...", [a, entry] { showFunctionsHelp(*a, GTK_ENTRY(entry)); });
    gtk_widget_show_all(m);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(b), m);
    return b;
}

void showTagToFilename(App& app) {
    ConvertDialog d = makeDialog(app, "tag-filename", "Tag - Filename");
    auto hist = app.settings.historyOf("ttf", {"%artist% - %title%", "$num(%track%,2) - %title%", "$num(%track%,2) %artist% - %title%",
                                               "%albumartist%/%album%/$num(%track%,2) %title%"});
    GtkWidget* fmt = comboEntry(hist, hist[0]);
    formatRow(app, d, "Format string ('/' creates directories, an absolute path moves the files):", fmt);
    addPreview(d, "Old filename", "New filename");
    App* a = &app;
    auto ts = targets(app);
    auto* dd = new ConvertDialog(d);
    g_signal_connect_data(d.win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {}), dd,
                          [](gpointer p, GClosure*) { delete static_cast<ConvertDialog*>(p); }, GConnectFlags(0));
    auto update = [a, fmt, ts, dd] {
        std::vector<std::pair<std::string, std::string>> rows;
        std::string f = comboEntryText(fmt);
        for (size_t i = 0; i < ts.size() && i < 300; i++) {
            std::string n = formatFilename(*ts[i], f, a->settings.rename, int(i + 1), int(ts.size()));
            std::string base = dirName(ts[i]->path);
            rows.push_back({baseName(ts[i]->path), n.empty() ? "(unchanged)" : shortPath(n, base)});
        }
        setPreview(*dd, rows, ts.size());
    };
    connect(comboEntryEntry(fmt), "changed", update);
    update();
    addButtons(d, [a, fmt, ts] {
        std::string f = comboEntryText(fmt);
        a->settings.remember("ttf", f);
        runChange(*a, "Tag - Filename", ts, [&](Track& t, int i) {
            return formatFilename(t, f, a->settings.rename, i + 1, int(ts.size()));
        });
    });
}

void showFilenameToTag(App& app) {
    ConvertDialog d = makeDialog(app, "filename-tag", "Filename - Tag");
    auto hist = app.settings.historyOf("ftt", {"%artist% - %title%", "%track% - %title%", "%track%. %title%",
                                               "%artist% - %album% - %track% - %title%", "%artist%/%album%/%track% %title%"});
    GtkWidget* fmt = comboEntry(hist, hist[0]);
    formatRow(app, d, "Format string (%dummy% skips a part, '/' matches parent directories):", fmt);
    addPreview(d, "Filename", "Fields");
    App* a = &app;
    auto ts = targets(app);
    auto* dd = new ConvertDialog(d);
    g_signal_connect_data(d.win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {}), dd,
                          [](gpointer p, GClosure*) { delete static_cast<ConvertDialog*>(p); }, GConnectFlags(0));
    auto update = [fmt, ts, dd] {
        GuessPattern g = compileGuess(comboEntryText(fmt));
        std::vector<std::pair<std::string, std::string>> rows;
        for (size_t i = 0; i < ts.size() && i < 300; i++) {
            std::string src = guessSource(ts[i]->path, g.separators);
            std::vector<std::pair<std::string, std::string>> vals;
            std::string out;
            if (!g.ok)
                out = g.error;
            else if (!guessValues(g, src, vals))
                out = "(no match)";
            else
                for (const auto& [f, v] : vals) out += (out.empty() ? "" : "  |  ") + asciiLower(f) + ": " + v;
            rows.push_back({src, out});
        }
        setPreview(*dd, rows, ts.size());
    };
    connect(comboEntryEntry(fmt), "changed", update);
    update();
    addButtons(d, [a, fmt, ts] {
        std::string f = comboEntryText(fmt);
        a->settings.remember("ftt", f);
        GuessPattern g = compileGuess(f);
        if (!g.ok) {
            errorDialog(GTK_WINDOW(a->window), g.error);
            return;
        }
        runChange(*a, "Filename - Tag", ts, [&](Track& t, int) {
            std::vector<std::pair<std::string, std::string>> vals;
            if (guessValues(g, guessSource(t.path, g.separators), vals))
                for (const auto& [k, v] : vals) t.fields.set(k, v);
            return std::string();
        });
    });
}

void showFilenameToFilename(App& app) {
    ConvertDialog d = makeDialog(app, "filename-filename", "Filename - Filename");
    auto oh = app.settings.historyOf("ftf_old", {"%1 - %2", "%1 - %2 - %3"});
    auto nh = app.settings.historyOf("ftf_new", {"%2 - %1", "%1 - %3"});
    GtkWidget* oldF = comboEntry(oh, oh[0]);
    GtkWidget* newF = comboEntry(nh, nh[0]);
    formatRow(app, d, "Old filename pattern (%1, %2 ... capture parts of the name):", oldF);
    formatRow(app, d, "New filename pattern:", newF);
    addPreview(d, "Old filename", "New filename");
    App* a = &app;
    auto ts = targets(app);
    auto* dd = new ConvertDialog(d);
    g_signal_connect_data(d.win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {}), dd,
                          [](gpointer p, GClosure*) { delete static_cast<ConvertDialog*>(p); }, GConnectFlags(0));
    auto compute = [a](const Track& t, const std::string& o, const std::string& n) -> std::string {
        std::string nn;
        if (!filenameToFilename(stem(t.path), o, n, nn)) return "";
        std::string ext = extension(t.path);
        return joinPath(dirName(t.path), sanitizeFilenamePart(nn, a->settings.rename.windowsSafe, a->settings.rename.invalidReplacement) +
                                             (ext.empty() ? "" : "." + ext));
    };
    auto update = [oldF, newF, ts, dd, compute] {
        std::vector<std::pair<std::string, std::string>> rows;
        for (size_t i = 0; i < ts.size() && i < 300; i++) {
            std::string n = compute(*ts[i], comboEntryText(oldF), comboEntryText(newF));
            rows.push_back({baseName(ts[i]->path), n.empty() ? "(no match)" : baseName(n)});
        }
        setPreview(*dd, rows, ts.size());
    };
    connect(comboEntryEntry(oldF), "changed", update);
    connect(comboEntryEntry(newF), "changed", update);
    update();
    addButtons(d, [a, oldF, newF, ts, compute] {
        std::string o = comboEntryText(oldF), n = comboEntryText(newF);
        a->settings.remember("ftf_old", o);
        a->settings.remember("ftf_new", n);
        runChange(*a, "Filename - Filename", ts, [&](Track& t, int) { return compute(t, o, n); });
    });
}

void showTextfileToTag(App& app) {
    ConvertDialog d = makeDialog(app, "textfile-tag", "Text file - Tag", 560);
    App* a = &app;
    gtk_box_pack_start(GTK_BOX(d.box), label("Text file (one line per file, in list order; or paste text below):"), FALSE, FALSE, 0);
    GtkWidget* frow = hbox(4);
    GtkWidget* path = entry("");
    GtkWidget* text = textArea("", true);
    gtk_box_pack_start(GTK_BOX(frow), path, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(frow), button("_Browse...", [a, path, text] {
                           std::string last = a->currentDir;
                           std::string p = chooseFile(GTK_WINDOW(a->window), false, "Select text file",
                                                      {{"Text files", {"*.txt", "*.csv", "*.tsv", "*.lst"}}}, "", last);
                           if (p.empty()) return;
                           gtk_entry_set_text(GTK_ENTRY(path), p.c_str());
                           std::string t;
                           readFile(p, t);
                           if (startsWith(t, "\xEF\xBB\xBF")) t = t.substr(3);
                           textAreaSet(text, fixUtf8(replaceAll(t, "\r\n", "\n")));
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(frow), button("From _clipboard", [text] {
                           gchar* t = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
                           if (t) textAreaSet(text, t);
                           g_free(t);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d.box), frow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d.box), scrolled(text, 110), FALSE, TRUE, 0);
    auto hist = app.settings.historyOf("tff", {"%title%", "%track%. %title%", "%track% - %artist% - %title%", "%title% %dummy%"});
    GtkWidget* fmt = comboEntry(hist, hist[0]);
    formatRow(app, d, "Format string:", fmt);
    addPreview(d, "File", "Fields");
    auto ts = targets(app);
    auto* dd = new ConvertDialog(d);
    g_signal_connect_data(d.win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {}), dd,
                          [](gpointer p, GClosure*) { delete static_cast<ConvertDialog*>(p); }, GConnectFlags(0));
    auto lines = [text] {
        std::vector<std::string> out;
        for (const auto& l : split(textAreaText(text), "\n"))
            if (!trim(l).empty()) out.push_back(trimRight(l));
        return out;
    };
    auto update = [fmt, ts, dd, lines] {
        GuessPattern g = compileGuess(comboEntryText(fmt));
        auto ls = lines();
        std::vector<std::pair<std::string, std::string>> rows;
        for (size_t i = 0; i < ts.size() && i < 300; i++) {
            std::string out;
            if (i >= ls.size())
                out = "(no line)";
            else {
                std::vector<std::pair<std::string, std::string>> vals;
                if (!g.ok) out = g.error;
                else if (!guessValues(g, ls[i], vals)) out = "(no match: " + ls[i] + ")";
                else
                    for (const auto& [f, v] : vals) out += (out.empty() ? "" : "  |  ") + asciiLower(f) + ": " + v;
            }
            rows.push_back({baseName(ts[i]->path), out});
        }
        setPreview(*dd, rows, ts.size());
    };
    connect(comboEntryEntry(fmt), "changed", update);
    connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), "changed", update);
    update();
    g_object_set_data(G_OBJECT(d.win), "at-text", text);
    addButtons(d, [a, fmt, ts, lines] {
        std::string f = comboEntryText(fmt);
        a->settings.remember("tff", f);
        GuessPattern g = compileGuess(f);
        if (!g.ok) {
            errorDialog(GTK_WINDOW(a->window), g.error);
            return;
        }
        auto ls = lines();
        runChange(*a, "Text file - Tag", ts, [&](Track& t, int i) {
            std::vector<std::pair<std::string, std::string>> vals;
            if (size_t(i) < ls.size() && guessValues(g, ls[size_t(i)], vals))
                for (const auto& [k, v] : vals) t.fields.set(k, v);
            return std::string();
        });
    });
}

void showTagToTag(App& app) {
    ConvertDialog d = makeDialog(app, "tag-tag", "Tag - Tag");
    App* a = &app;
    gtk_box_pack_start(GTK_BOX(d.box), label("Field:"), FALSE, FALSE, 0);
    auto fh = app.settings.historyOf("ttt_field", kCommonFields);
    GtkWidget* field = comboEntry(fh, fh[0]);
    gtk_box_pack_start(GTK_BOX(d.box), field, FALSE, FALSE, 0);
    auto hist = app.settings.historyOf("ttt", {"$caps(%title%)", "%artist%", "$num(%track%,2)", "$trim(%title%)",
                                               "$regexp(%title%,'\\s*\\(.*\\)$',)"});
    GtkWidget* fmt = comboEntry(hist, hist[0]);
    formatRow(app, d, "Format string:", fmt);
    addPreview(d, "Current value", "New value");
    auto ts = targets(app);
    auto* dd = new ConvertDialog(d);
    g_signal_connect_data(d.win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {}), dd,
                          [](gpointer p, GClosure*) { delete static_cast<ConvertDialog*>(p); }, GConnectFlags(0));
    auto update = [field, fmt, ts, dd] {
        std::string f = asciiUpper(trim(comboEntryText(field)));
        std::vector<std::pair<std::string, std::string>> rows;
        for (size_t i = 0; i < ts.size() && i < 300; i++) {
            ScriptEnv env;
            env.track = ts[i];
            env.counter = int(i + 1);
            env.total = int(ts.size());
            std::string cur = f == "_FILENAME" ? baseName(ts[i]->path) : ts[i]->fields.get(f);
            rows.push_back({cur, evalScript(comboEntryText(fmt), env)});
        }
        setPreview(*dd, rows, ts.size());
    };
    connect(comboEntryEntry(fmt), "changed", update);
    connect(comboEntryEntry(field), "changed", update);
    update();
    addButtons(d, [a, field, fmt, ts] {
        std::string f = asciiUpper(trim(comboEntryText(field))), s = comboEntryText(fmt);
        if (f.empty()) return;
        a->settings.remember("ttt_field", f);
        a->settings.remember("ttt", s);
        runChange(*a, "Tag - Tag", ts, [&](Track& t, int i) -> std::string {
            if (f == "_FILENAME") return formatFilename(t, s, a->settings.rename, i + 1, int(ts.size()));
            formatField(t, f, s, i + 1, int(ts.size()));
            return "";
        });
    });
}

void showAutoNumbering(App& app) {
    ConvertDialog d = makeDialog(app, "autonumber", "Auto-numbering Wizard", 420);
    App* a = &app;
    GtkWidget* g = grid();
    GtkWidget* start = spin(0, 9999, 1, 1, 0);
    GtkWidget* zeros = check("_Leading zeros for tracknumbers (01, 02, ...)", true);
    GtkWidget* total = check("Save _total count of tracks (01/12)", false);
    GtkWidget* reset = check("Reset counter for each _directory", true);
    GtkWidget* disc = check("Set _discnumbers too", false);
    GtkWidget* discStart = spin(0, 999, 1, 1, 0);
    GtkWidget* discDir = check("Next disc on change of di_rectory", true);
    GtkWidget* discTotal = check("Save total count of _discs (1/2)", false);
    int r = 0;
    gridRow(g, r++, "Begin at tracknumber:", start);
    gtk_grid_attach(GTK_GRID(g), zeros, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), total, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), reset, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), disc, 0, r++, 3, 1);
    gridRow(g, r++, "Begin at discnumber:", discStart);
    gtk_grid_attach(GTK_GRID(g), discDir, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), discTotal, 0, r++, 3, 1);
    gtk_box_pack_start(GTK_BOX(d.box), frame("Assign track- and discnumbers (in the current list order)", g), FALSE, FALSE, 0);
    auto ts = targets(app);
    gtk_box_pack_start(GTK_BOX(d.box), label(std::to_string(ts.size()) + " files will be numbered.", true), FALSE, FALSE, 0);
    addButtons(d, [a, ts, start, zeros, total, reset, disc, discStart, discDir, discTotal] {
        NumberingOptions o;
        o.startTrack = int(spinValue(start));
        o.leadingZeros = checked(zeros);
        o.saveTotal = checked(total);
        o.resetPerDirectory = checked(reset);
        o.setDisc = checked(disc);
        o.startDisc = int(spinValue(discStart));
        o.discPerDirectory = checked(discDir);
        o.saveDiscTotal = checked(discTotal);
        std::vector<Track*> copy = ts;
        runChange(*a, "Auto-numbering", ts, [&](Track& t, int i) {
            if (i == 0) autoNumber(copy, o);
            (void)t;
            return std::string();
        });
    });
}

// ── ReplayGain ───────────────────────────────────────────────────────────────

namespace {

// rsgain changes the files on disk, so afterwards they are read again like "Read tag" does.
void runReplayGainOp(App& app, std::vector<Track*> ts, at::ReplayGainOptions o, at::ReplayGainMode mode) {
    App* a = &app;
    if (app.busy || !app.maybeSavePanel()) return;
    for (const Track* t : ts)
        if (t->dirty) {
            errorDialog(GTK_WINDOW(app.window), "Some of these files have unsaved tag changes. Save them first.");
            return;
        }
    std::vector<const Track*> ct(ts.begin(), ts.end());
    auto groups = std::make_shared<std::vector<at::ReplayGainGroup>>(
        at::replayGainGroups(ct, mode == at::ReplayGainMode::Remove ? at::ReplayGainOptions::Group::None : o.group));
    auto rep = std::make_shared<at::ReplayGainReport>();
    app.busy = true;
    app.setStatus(mode == at::ReplayGainMode::Remove ? "Removing ReplayGain tags ..." : "ReplayGain: measuring loudness ...");
    runAsync([a, groups, rep, o, mode] {
        at::runReplayGain(*groups, o, mode, *rep, [a](size_t done, size_t total, const std::string& name) {
            if (gOffscreen || !total) return;
            // Called on the worker thread: the status bar is set from the main loop.
            auto* msg = new std::pair<App*, std::string>(
                a, "ReplayGain ... " + std::to_string(done) + " of " + std::to_string(total) +
                       (name.empty() ? "" : "  (" + baseName(name) + ")"));
            g_idle_add(+[](gpointer d) -> gboolean {
                auto* m = static_cast<std::pair<App*, std::string>*>(d);
                if (m->first->busy) m->first->setStatus(m->second);
                delete m;
                return G_SOURCE_REMOVE;
            }, msg);
        });
    }, [a, ts, rep, mode] {
        for (Track* t : ts) {
            Track f;
            readTrack(t->path, f);
            *t = std::move(f);
        }
        a->busy = false;
        a->refreshTracks(ts);
        a->panelFromSelection();
        size_t files = 0, albums = 0;
        for (const auto& r : rep->rows) (r.album ? albums : files)++;
        std::string summary = mode == at::ReplayGainMode::Remove
                                  ? "ReplayGain tags removed from " + std::to_string(rep->errors.empty() ? rep->files : files) + " files."
                                  : "ReplayGain written to " + std::to_string(files) + " files" +
                                        (albums ? ", album gain for " + std::to_string(albums) + (albums == 1 ? " album" : " albums") : "") + ".";
        if (rep->errors.empty())
            a->setStatus(summary);
        else
            a->showErrors(rep->errors, summary);
    });
}

}  // namespace

void showReplayGain(App& app) {
    App* a = &app;
    if (at::findRsgain().empty()) {
        errorDialog(GTK_WINDOW(app.window),
                    "ReplayGain needs the program rsgain, which is not installed.\n\n"
                    "Arch Linux: the rsgain package from the AUR.\nOther systems: https://github.com/complexlogic/rsgain");
        return;
    }
    auto ts = targets(app);
    if (ts.empty()) {
        app.setStatus("No files to scan.");
        return;
    }
    ConvertDialog d = makeDialog(app, "replaygain", "ReplayGain", 470);
    const at::ReplayGainOptions o = app.settings.replayGain;
    GtkWidget* g = grid();
    GtkWidget* action = combo({"Measure loudness and write ReplayGain tags", "Remove ReplayGain tags"}, 0);
    GtkWidget* group = combo({"Track gain only", "Album gain: each folder is an album", "Album gain: files with the same Album tag",
                              "Album gain: all files are one album"}, int(o.group));
    GtkWidget* target = spin(-30, -5, 0.5, o.target, 1);
    GtkWidget* clip = combo({"Off", "For positive gains", "Always"}, o.clip == 'n' ? 0 : o.clip == 'a' ? 2 : 1);
    GtkWidget* maxPeak = spin(-30, 0, 0.1, o.maxPeak, 1);
    GtkWidget* truePeak = check("Use _true peak instead of sample peak (slower)", o.truePeak);
    GtkWidget* skip = check("_Skip files that already have ReplayGain tags", o.skipExisting);
    GtkWidget* lowercase = check("_Lower-case tag names (some players need them)", o.lowercase);
    const std::string opusModes = "drsta";
    GtkWidget* opus = combo({"ReplayGain tags", "R128 tags", "R128 tags at -23 LUFS", "Track gain in the Opus header",
                             "Album gain in the Opus header"}, int(std::max<size_t>(0, opusModes.find(o.opusMode) % opusModes.size())));
    int r = 0;
    gridRow(g, r++, "Action:", action);
    gridRow(g, r++, "Albums:", group);
    gridRow(g, r++, "Target loudness:", target, label("LUFS (ReplayGain 2.0 is -18)", true));
    gridRow(g, r++, "Clipping protection:", clip);
    gridRow(g, r++, "Keep peaks under:", maxPeak, label("dB", true));
    gridRow(g, r++, "Opus files:", opus);
    gtk_grid_attach(GTK_GRID(g), truePeak, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), skip, 0, r++, 3, 1);
    gtk_grid_attach(GTK_GRID(g), lowercase, 0, r++, 3, 1);
    gtk_box_pack_start(GTK_BOX(d.box), frame("ReplayGain 2.0, measured and written by rsgain", g), FALSE, FALSE, 0);
    GtkWidget* info = label("", true);
    gtk_box_pack_start(GTK_BOX(d.box), info, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d.box),
                       label("rsgain changes the files directly, so this is not on the Undo list. Use \"Remove ReplayGain tags\" to take it back.", true),
                       FALSE, FALSE, 0);
    auto update = [ts, action, group, target, clip, maxPeak, truePeak, skip, lowercase, opus, info] {
        bool remove = comboIndex(action) == 1;
        for (GtkWidget* w : {group, target, clip, maxPeak, truePeak, skip, lowercase, opus}) gtk_widget_set_sensitive(w, !remove);
        gtk_widget_set_sensitive(maxPeak, !remove && comboIndex(clip) != 0);
        std::vector<const Track*> ct(ts.begin(), ts.end());
        size_t have = 0;
        for (const Track* t : ct)
            if (!at::replayGainSummary(t->fields).empty()) have++;
        std::string text = std::to_string(ts.size()) + (ts.size() == 1 ? " file, " : " files, ") + std::to_string(have) + " with ReplayGain tags";
        if (!remove) {
            size_t albums = 0;
            for (const auto& gr : at::replayGainGroups(ct, at::ReplayGainOptions::Group(comboIndex(group))))
                if (gr.album) albums++;
            if (comboIndex(group) != 0) text += "; " + std::to_string(albums) + (albums == 1 ? " album" : " albums");
        }
        gtk_label_set_text(GTK_LABEL(info), (text + ".").c_str());
    };
    onChanged(action, update);
    onChanged(group, update);
    onChanged(clip, update);
    addButtons(d, [a, ts, action, group, target, clip, maxPeak, truePeak, skip, lowercase, opus, opusModes] {
        at::ReplayGainOptions n = a->settings.replayGain;
        n.group = at::ReplayGainOptions::Group(comboIndex(group));
        n.target = spinValue(target);
        n.clip = "npa"[std::clamp(comboIndex(clip), 0, 2)];
        n.maxPeak = spinValue(maxPeak);
        n.truePeak = checked(truePeak);
        n.skipExisting = checked(skip);
        n.lowercase = checked(lowercase);
        n.opusMode = opusModes[size_t(std::clamp(comboIndex(opus), 0, 4))];
        bool remove = comboIndex(action) == 1;
        if (!remove) {
            a->settings.replayGain = n;
            at::saveSettings(a->settings);
        }
        n.keepFileTime = a->settings.write.keepFileTime;
        n.id3v2Version = 0;   // rsgain keeps the version a file has
        runReplayGainOp(*a, ts, n, remove ? at::ReplayGainMode::Remove : at::ReplayGainMode::Write);
    });
    update();
}

}  // namespace atgui
