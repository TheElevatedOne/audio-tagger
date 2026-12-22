// File and tag operations of the main window (menus, tool bar, context menu).
#include <gio/gio.h>

#include <algorithm>

#include "app.hpp"
#include "cover.hpp"
#include "playlist.hpp"
#include "script.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

namespace {

GtkWindow* win(App& app) { return GTK_WINDOW(app.window); }

bool needSelection(App& app, const std::vector<Track*>& sel) {
    if (!sel.empty()) return true;
    app.setStatus("Please select one or more files first.");
    return false;
}

void removeIndices(App& app, std::vector<int> idx) {
    std::sort(idx.rbegin(), idx.rend());
    for (int i : idx) app.tracks.erase(app.tracks.begin() + i);
    app.panel.tracks.clear();
    app.rebuildList(false);
    app.panelFromSelection();
}

std::string tagsAsText(const Track& t) {
    std::string out;
    for (const auto& f : t.fields.list())
        for (const auto& v : f.values) out += f.name + "=" + replaceAll(v, "\n", "\\n") + "\n";
    return out;
}

}  // namespace

void doSave(App& app) {
    if (app.panelDirty()) {
        savePanel(app);
        return;
    }
    auto sel = app.selected();
    std::vector<Track*> dirty;
    for (auto* t : sel)
        if (t->fields != t->savedFields || !(t->pictures == t->savedPictures)) dirty.push_back(t);
    if (dirty.empty()) {
        app.setStatus("No changes to save.");
        return;
    }
    app.writeTracks(dirty, "Save tag");
}

void doRemoveTags(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    if (app.settings.confirmRemoveTags && !confirm(win(app), "Do you want to remove the tags of the selected files?")) return;
    UndoStep step = app.beginStep("Remove tag", sel);
    std::vector<std::string> errors;
    int n = 0;
    size_t i = 0;
    for (auto* t : sel) {
        i++;
        if (sel.size() > 20) app.progress("Removing tag data", i, sel.size());
        std::string err;
        if (removeTags(*t, {}, err))
            n++;
        else
            errors.push_back(err);
    }
    app.commitStep(std::move(step), sel);
    app.refreshTracks(sel);
    app.panelFromSelection();
    app.showErrors(errors, "Tag removed from " + std::to_string(n) + " of " + std::to_string(sel.size()) + " files.");
}

void doRemoveTagTypes(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    GtkWidget* w = dialogWindow(win(app), "Remove Tag Types", 360, 220);
    app.dialogs["remove-tag-types"] = w;
    GtkWidget* box = vbox(8, 12);
    gtk_box_pack_start(GTK_BOX(box), label("Do you want to remove the following tag types?\n(MP3 files only; other formats keep "
                                           "their single tag.)"),
                       FALSE, FALSE, 0);
    GtkWidget* v1 = check("ID3v_1", true);
    GtkWidget* v2 = check("ID3v_2", false);
    GtkWidget* ape = check("_APEv2", true);
    for (auto* c : {v1, v2, ape}) gtk_box_pack_start(GTK_BOX(box), c, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), label("Tags may contain volume normalisation data (such as MP3GAIN_UNDO) needed to "
                                           "restore original levels.",
                                           true),
                       FALSE, FALSE, 0);
    App* a = &app;
    GtkWidget* ok = button("_Remove", [a, w, v1, v2, ape] {
        std::vector<std::string> types;
        if (checked(v1)) types.push_back("ID3v1");
        if (checked(v2)) types.push_back("ID3v2");
        if (checked(ape)) types.push_back("APE");
        gtk_widget_destroy(w);
        a->dialogs.erase("remove-tag-types");
        if (types.empty()) return;
        auto s = a->selected();
        UndoStep step = a->beginStep("Remove tag", s);
        std::vector<std::string> errors;
        int n = 0;
        for (auto* t : s) {
            if (t->info.format != "MP3" && t->info.format != "MP2") continue;
            std::string err;
            if (removeTags(*t, types, err)) n++;
            else errors.push_back(err);
        }
        a->commitStep(std::move(step), s);
        a->refreshTracks(s);
        a->panelFromSelection();
        a->showErrors(errors, "Removed tag types from " + std::to_string(n) + " files.");
    });
    GtkWidget* cancel = button("_Cancel", [w] { gtk_widget_destroy(w); });
    g_signal_connect(w, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer d) { static_cast<App*>(d)->dialogs.erase("remove-tag-types"); }), &app);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({cancel, ok}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void doCopyTags(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    app.clipboard.clear();
    std::string text;
    for (auto* t : sel) {
        app.clipboard.push_back({t->fields, t->pictures});
        if (!text.empty()) text += "\n";
        text += tagsAsText(*t);
    }
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text.c_str(), -1);
    app.setStatus("Copied tags of " + std::to_string(sel.size()) + " files to the clipboard.");
}

void doCutTags(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    if (!confirm(win(app), "Do you want to remove the tags of the selected files and copy the tags onto the clipboard?")) return;
    doCopyTags(app);
    for (auto* t : sel) {
        t->fields.clear();
        t->pictures.clear();
    }
    app.writeTracks(sel, "Cut tag");
    app.panelFromSelection();
}

void doPasteTags(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    auto clip = app.clipboard;
    if (clip.empty()) {
        // Text in FIELD=value lines from another program (or another Audio Tagger).
        gchar* text = testHooks().active ? nullptr : gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        if (text) {
            for (const auto& block : split(replaceAll(text, "\r\n", "\n"), "\n\n")) {
                Fields f;
                for (const auto& line : split(block, "\n")) {
                    size_t eq = line.find('=');
                    if (eq == std::string::npos || eq == 0) continue;
                    f.add(line.substr(0, eq), replaceAll(line.substr(eq + 1), "\\n", "\n"));
                }
                if (!f.empty()) clip.push_back({f, {}});
            }
            g_free(text);
        }
    }
    if (clip.empty()) {
        app.setStatus("The clipboard contains no tags.");
        return;
    }
    if (!confirm(win(app), "Do you want to paste the content of the clipboard as the new tags of the selected files?")) return;
    for (size_t i = 0; i < sel.size(); i++) {
        // One clipboard entry per file when the counts match, else the first for all.
        const auto& c = clip.size() == sel.size() ? clip[i] : clip[0];
        sel[i]->fields = c.first;
        if (!c.second.empty() || clip.size() == sel.size()) sel[i]->pictures = c.second;
    }
    app.writeTracks(sel, "Paste tag");
    app.panelFromSelection();
}

void doCopyAsText(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    GtkWidget* w = dialogWindow(win(app), "Copy as Text", 520, 300);
    app.dialogs["copy-as-text"] = w;
    g_signal_connect(w, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer d) { static_cast<App*>(d)->dialogs.erase("copy-as-text"); }), &app);
    GtkWidget* box = vbox(6, 12);
    gtk_box_pack_start(GTK_BOX(box), label("Format string:"), FALSE, FALSE, 0);
    auto hist = app.settings.historyOf("copytext", {"%artist% - %title%", "%_path%", "$num(%track%,2). %title% (%_length%)",
                                                     "%artist%\t%album%\t%title%"});
    GtkWidget* fmt = comboEntry(hist, hist[0]);
    GtkWidget* frow = hbox(4);
    gtk_box_pack_start(GTK_BOX(frow), fmt, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(frow), formatHelpButton(app, fmt), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), frow, FALSE, FALSE, 0);
    GtkWidget* preview = textArea("", true);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(preview), FALSE);
    gtk_box_pack_start(GTK_BOX(box), scrolled(preview, 120), TRUE, TRUE, 0);
    App* a = &app;
    auto render = [a, fmt] {
        std::string out;
        auto s = a->selected();
        for (size_t i = 0; i < s.size(); i++) {
            ScriptEnv env;
            env.track = s[i];
            env.counter = int(i + 1);
            env.total = int(s.size());
            out += evalScript(comboEntryText(fmt), env) + "\n";
        }
        return out;
    };
    auto update = [preview, render] { textAreaSet(preview, render()); };
    connect(comboEntryEntry(fmt), "changed", update);
    update();
    GtkWidget* copyB = button("C_opy", [a, w, fmt, render] {
        std::string out = render();
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), out.c_str(), -1);
        a->settings.remember("copytext", comboEntryText(fmt));
        a->setStatus("Copied the text of " + std::to_string(a->selected().size()) + " files to the clipboard.");
        gtk_widget_destroy(w);
    });
    gtk_box_pack_start(GTK_BOX(box), buttonRow({button("_Cancel", [w] { gtk_widget_destroy(w); }), copyB}), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
}

void doRename(App& app) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    if (sel.size() > 1) {
        showTagToFilename(app);
        return;
    }
    Track* t = sel[0];
    std::string name = stem(t->path);
    if (!askText(win(app), "Rename", "New file name (without extension):", name)) return;
    name = trim(name);
    if (name.empty()) return;
    std::string ext = extension(t->path);
    std::string to = joinPath(dirName(t->path), sanitizeFilenamePart(name, app.settings.rename.windowsSafe,
                                                                     app.settings.rename.invalidReplacement) +
                                                    (ext.empty() ? "" : "." + ext));
    if (to == t->path) return;
    UndoStep step = app.beginStep("Rename", {t});
    std::string err;
    if (!renameFile(t->path, to, err)) {
        errorDialog(win(app), err);
        return;
    }
    t->path = to;
    app.commitStep(std::move(step), {t});
    app.refreshTracks({t});
    app.panelFromSelection();
    app.setStatus("Renamed 1 of 1 files.");
}

void doDeleteFiles(App& app) {
    auto idx = app.selectedIndices();
    if (idx.empty()) return;
    if (app.settings.confirmDeleteFiles &&
        !confirm(win(app), "Do you want to move the " + std::to_string(idx.size()) + " selected files to the trash?"))
        return;
    std::vector<std::string> errors;
    std::vector<int> gone;
    for (int i : idx) {
        GFile* f = g_file_new_for_path(app.tracks[size_t(i)]->path.c_str());
        GError* e = nullptr;
        if (g_file_trash(f, nullptr, &e))
            gone.push_back(i);
        else {
            errors.push_back(std::string("File \"") + app.tracks[size_t(i)]->path + "\" cannot be deleted: " + (e ? e->message : ""));
            if (e) g_error_free(e);
        }
        g_object_unref(f);
    }
    removeIndices(app, gone);
    app.showErrors(errors, "Moved " + std::to_string(gone.size()) + " files to the trash.");
}

void doCopyMoveFiles(App& app, bool move) {
    auto sel = app.selected();
    if (!needSelection(app, sel)) return;
    std::string last = app.currentDir;
    std::string dir = chooseFolder(win(app), move ? "Move to" : "Copy to", last);
    if (dir.empty()) return;
    std::vector<std::string> errors;
    int n = 0;
    UndoStep step = app.beginStep("Move", sel);
    for (auto* t : sel) {
        std::string to = joinPath(dir, baseName(t->path));
        if (to == t->path) continue;
        std::string err;
        if (move) {
            if (renameFile(t->path, to, err)) {
                t->path = to;
                n++;
            } else {
                errors.push_back(err);
            }
        } else {
            GFile* a = g_file_new_for_path(t->path.c_str());
            GFile* b = g_file_new_for_path(to.c_str());
            GError* e = nullptr;
            if (g_file_copy(a, b, G_FILE_COPY_ALL_METADATA, nullptr, nullptr, nullptr, &e))
                n++;
            else {
                errors.push_back(std::string("Cannot copy \"") + t->path + "\": " + (e ? e->message : ""));
                if (e) g_error_free(e);
            }
            g_object_unref(a);
            g_object_unref(b);
        }
    }
    if (move) {
        app.commitStep(std::move(step), sel);
        app.refreshTracks(sel);
    }
    app.showErrors(errors, std::string(move ? "Moved " : "Copied ") + std::to_string(n) + " of " + std::to_string(sel.size()) + " files.");
}

void doPlay(App& app) {
    auto sel = app.selected();
    if (sel.empty() || testHooks().active) return;
    std::string uri;
    if (sel.size() == 1) {
        gchar* u = g_filename_to_uri(sel[0]->path.c_str(), nullptr, nullptr);
        uri = u ? u : "";
        g_free(u);
    } else {
        std::string pl = std::string(g_get_user_cache_dir()) + "/audio-tagger/play.m3u8";
        std::vector<const Track*> ct(sel.begin(), sel.end());
        PlaylistOptions po;
        po.relative = false;
        std::string err;
        if (!writePlaylist(pl, ct, po, err)) return;
        gchar* u = g_filename_to_uri(pl.c_str(), nullptr, nullptr);
        uri = u ? u : "";
        g_free(u);
    }
    GError* e = nullptr;
    if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &e)) {
        errorDialog(win(app), std::string("Cannot open file for playing: ") + (e ? e->message : ""));
        if (e) g_error_free(e);
    } else {
        app.setStatus("Playing file \"" + baseName(sel[0]->path) + "\"...");
    }
}

void doOpenFolder(App& app) {
    auto sel = app.selected();
    std::string path = sel.empty() ? app.currentDir : sel[0]->path;
    if (path.empty() || testHooks().active) return;
    // Ask the file manager to highlight the file; fall back to opening the directory.
    gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    bool ok = false;
    if (bus && uri && !sel.empty()) {
        const gchar* uris[] = {uri, nullptr};
        GVariant* r = g_dbus_connection_call_sync(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                                                  "org.freedesktop.FileManager1", "ShowItems", g_variant_new("(^ass)", uris, ""),
                                                  nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
        if (r) {
            ok = true;
            g_variant_unref(r);
        }
    }
    if (bus) g_object_unref(bus);
    if (!ok) {
        std::string dir = sel.empty() ? path : dirName(path);
        gchar* du = g_filename_to_uri(dir.c_str(), nullptr, nullptr);
        if (du) g_app_info_launch_default_for_uri(du, nullptr, nullptr);
        g_free(du);
    }
    g_free(uri);
}

void doPlaylist(App& app, bool selectedOnly) {
    auto ts = selectedOnly ? app.selected() : app.all();
    if (ts.empty()) return;
    // A playlist of all files is named after the working directory (%_directory% of a file in it).
    Track anchor;
    anchor.path = joinPath(app.currentDir, "playlist");
    ScriptEnv env;
    env.track = (!selectedOnly && !app.currentDir.empty()) ? &anchor : ts[0];
    env.filenameMode = true;
    std::string name = sanitizeFilenamePart(evalScript(app.settings.playlistName, env), false);
    if (trim(name).empty()) name = "playlist";
    name += app.settings.playlistUtf8 ? ".m3u8" : ".m3u";
    std::string last = app.currentDir.empty() ? dirName(ts[0]->path) : app.currentDir;
    std::string path = chooseFile(win(app), true, "Create playlist with this name", {{"Playlists", {"*.m3u8", "*.m3u"}}}, name, last);
    if (path.empty()) return;
    PlaylistOptions po;
    po.extended = app.settings.playlistExtended;
    po.relative = app.settings.playlistRelative;
    std::vector<const Track*> ct(ts.begin(), ts.end());
    std::string err;
    if (!writePlaylist(path, ct, po, err)) {
        errorDialog(win(app), err);
        return;
    }
    app.setStatus("Playlist \"" + baseName(path) + "\" created from " + std::string(selectedOnly ? "selected" : "all") + " (" +
                  std::to_string(ts.size()) + ") files.");
}

void doLoadPlaylist(App& app) {
    std::string last = app.currentDir;
    std::string path = chooseFile(win(app), false, "Load Playlist/Cuesheet",
                                  {{"Supported files", {"*.m3u", "*.m3u8", "*.pls", "*.cue"}}}, "", last);
    if (path.empty()) return;
    auto files = readPlaylist(path);
    if (files.empty()) {
        errorDialog(win(app), "The playlist contains no files that exist.");
        return;
    }
    app.currentDir = dirName(path);
    app.updateTitle();
    app.loadPaths(files, false);
}

void doChangeDir(App& app) {
    std::string last = app.currentDir.empty() ? homeDir() : app.currentDir;
    std::string dir = chooseFolder(win(app), "Please select a directory that contains audio files.", last);
    if (!dir.empty()) app.loadDirectory(dir);
}

void doAddDir(App& app) {
    std::string last = app.currentDir.empty() ? homeDir() : app.currentDir;
    std::string dir = chooseFolder(win(app), "Add directory", last);
    if (!dir.empty()) app.loadPaths({dir}, true);
}

void doFavoriteDir(App& app) {
    if (!app.settings.favoriteDir.empty() && isDirectory(app.settings.favoriteDir)) {
        app.loadDirectory(app.settings.favoriteDir);
        return;
    }
    if (app.currentDir.empty()) {
        infoDialog(win(app), "No favorite directory is set (Options > General).");
        return;
    }
    if (confirm(win(app), "No favorite directory is set. Use the current directory?\n\n" + app.currentDir))
        app.settings.favoriteDir = app.currentDir;
}

void doRemoveFromList(App& app) {
    auto idx = app.selectedIndices();
    if (idx.empty()) return;
    // Select the row after the removed ones.
    removeIndices(app, idx);
}

void doInvertSelection(App& app) {
    auto sel = app.selectedIndices();
    std::vector<int> inv;
    for (int i : app.view)
        if (std::find(sel.begin(), sel.end(), i) == sel.end()) inv.push_back(i);
    app.select(inv);
}

void doRunTool(App& app, const std::string& tool) {
    auto p = split(tool, "|");
    if (p.size() < 2) return;
    auto sel = app.selected();
    if (sel.empty() || testHooks().active) return;
    std::string cmd = p[1];
    auto run = [&](const std::string& c) {
        GError* e = nullptr;
        if (!g_spawn_command_line_async(c.c_str(), &e)) {
            errorDialog(win(app), std::string("Cannot start \"") + p[0] + "\": " + (e ? e->message : ""));
            if (e) g_error_free(e);
            return false;
        }
        return true;
    };
    auto q = [](const std::string& s) {
        gchar* x = g_shell_quote(s.c_str());
        std::string r = x;
        g_free(x);
        return r;
    };
    if (cmd.find("%F") != std::string::npos || cmd.find("%f") == std::string::npos) {
        std::string all;
        for (auto* t : sel) all += (all.empty() ? "" : " ") + q(t->path);
        std::string c = replaceAll(replaceAll(cmd, "%F", all), "%d", q(dirName(sel[0]->path)));
        if (cmd.find("%F") == std::string::npos) c += " " + all;
        run(c);
        return;
    }
    for (auto* t : sel)
        if (!run(replaceAll(replaceAll(cmd, "%f", q(t->path)), "%d", q(dirName(t->path))))) break;
}

// ---------------------------------------------------------------------------------------------
// Cover art (pending in the tag panel until saved, like the other panel fields)

void doCoverAdd(App& app) {
    if (app.panel.tracks.empty()) return;
    std::string last = app.currentDir;
    std::string path = chooseFile(win(app), false, "Add cover", {{"Images", {"*.jpg", "*.jpeg", "*.png", "*.gif", "*.bmp", "*.webp"}}},
                                  "", last);
    if (path.empty()) return;
    Picture p;
    std::string err;
    if (!loadPictureFile(path, p, err)) {
        errorDialog(win(app), err);
        return;
    }
    app.panel.newCover = p;
    app.panel.hasNewCover = true;
    app.panel.coverRemove = false;
    app.panel.coverDirty = true;
    if (app.panel.coverLabel) gtk_label_set_text(GTK_LABEL(app.panel.coverLabel), "New cover - save (Ctrl+S) to write it");
    if (app.panel.coverImage) {
        GdkPixbuf* pb = gdk_pixbuf_new_from_file_at_scale(path.c_str(), 220, 220, TRUE, nullptr);
        if (pb) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(app.panel.coverImage), pb);
            g_object_unref(pb);
        }
    }
}

void doCoverRemove(App& app) {
    if (app.panel.tracks.empty()) return;
    app.panel.coverRemove = true;
    app.panel.hasNewCover = false;
    app.panel.coverDirty = true;
    if (app.panel.coverImage) gtk_image_set_from_icon_name(GTK_IMAGE(app.panel.coverImage), "edit-delete", GTK_ICON_SIZE_DIALOG);
    if (app.panel.coverLabel) gtk_label_set_text(GTK_LABEL(app.panel.coverLabel), "Cover removed - save (Ctrl+S) to write it");
}

void doCoverExtract(App& app) {
    auto sel = app.selected();
    if (sel.empty()) return;
    const Picture* pic = nullptr;
    for (const auto& p : sel[0]->pictures)
        if (!pic || p.type == 3) pic = &p;
    if (!pic) {
        app.setStatus("The selected file has no cover.");
        return;
    }
    std::string last = dirName(sel[0]->path);
    std::string name = app.settings.coverFilename + "." + pictureExtension(*pic);
    std::string path = chooseFile(win(app), true, "Extract cover", {{"Images", {"*." + pictureExtension(*pic)}}}, name, last);
    if (path.empty()) return;
    if (!writeFile(path, pic->data)) {
        errorDialog(win(app), "Cannot write \"" + path + "\"");
        return;
    }
    app.setStatus("Cover saved to " + path);
}

void doCoverCopy(App& app) {
    auto sel = app.selected();
    if (sel.empty() || sel[0]->pictures.empty()) return;
    GdkPixbufLoader* l = gdk_pixbuf_loader_new();
    const std::string& d = sel[0]->pictures[0].data;
    gdk_pixbuf_loader_write(l, reinterpret_cast<const guchar*>(d.data()), d.size(), nullptr);
    gdk_pixbuf_loader_close(l, nullptr);
    GdkPixbuf* pb = gdk_pixbuf_loader_get_pixbuf(l);
    if (pb) gtk_clipboard_set_image(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), pb);
    g_object_unref(l);
    app.setStatus("Cover copied to the clipboard.");
}

void doCoverPaste(App& app) {
    if (app.panel.tracks.empty() || testHooks().active) return;
    GdkPixbuf* pb = gtk_clipboard_wait_for_image(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    if (!pb) {
        app.setStatus("The clipboard contains no image.");
        return;
    }
    gchar* buf = nullptr;
    gsize len = 0;
    if (gdk_pixbuf_save_to_buffer(pb, &buf, &len, "jpeg", nullptr, "quality", "92", nullptr)) {
        Picture p;
        p.data.assign(buf, len);
        p.mime = "image/jpeg";
        app.panel.newCover = p;
        app.panel.hasNewCover = true;
        app.panel.coverRemove = false;
        app.panel.coverDirty = true;
        GdkPixbuf* sc = gdk_pixbuf_scale_simple(pb, 220, std::max(1, 220 * gdk_pixbuf_get_height(pb) / std::max(1, gdk_pixbuf_get_width(pb))),
                                                GDK_INTERP_BILINEAR);
        if (app.panel.coverImage && sc) gtk_image_set_from_pixbuf(GTK_IMAGE(app.panel.coverImage), sc);
        if (sc) g_object_unref(sc);
        if (app.panel.coverLabel) gtk_label_set_text(GTK_LABEL(app.panel.coverLabel), "Pasted cover - save (Ctrl+S) to write it");
    }
    g_free(buf);
    g_object_unref(pb);
}

}  // namespace atgui
