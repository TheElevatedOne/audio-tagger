// Tag Sources (Ctrl+I MusicBrainz, Ctrl+Shift+I Discogs): search, pick a release, review how its
// tracks line up with the selected files, then write the tags (and the cover).
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>

#include "app.hpp"
#include "fetch.hpp"
#include "tagsources.hpp"
#include "textutil.hpp"
#include "widgets.hpp"

using namespace at;

namespace atgui {

std::function<bool(int, const std::string&, const std::string&, std::vector<TsRelease>&, std::string&)> gTsSearchOverride;
std::function<bool(int, const std::string&, TsRelease&, std::string&)> gTsReleaseOverride;

namespace {

struct AsyncJob {
    std::function<void()> work, done;
};

}  // namespace

void runAsync(std::function<void()> work, std::function<void()> done) {
    if (gOffscreen) {
        work();
        done();
        return;
    }
    auto* j = new AsyncJob{std::move(work), std::move(done)};
    std::thread([j] {
        j->work();
        g_idle_add(+[](gpointer d) -> gboolean {
            auto* job = static_cast<AsyncJob*>(d);
            job->done();
            delete job;
            return G_SOURCE_REMOVE;
        }, j);
    }).detach();
}

namespace {

struct TsState {
    TagSource src;
    TsConfig cfg;
    std::vector<Track*> files;
    std::vector<TsRelease> results;
    TsRelease release;
    std::vector<int> fileOrder;  // index into files for each row of the matching list
    Picture cover;
    bool haveCover = false;
    bool alive = true;
    GtkWidget* win = nullptr;
    GtkWidget* stack = nullptr;
    GtkWidget* artist = nullptr;
    GtkWidget* album = nullptr;
    GtkListStore* resStore = nullptr;
    GtkWidget* resView = nullptr;
    GtkWidget* status = nullptr;
    GtkListStore* matchStore = nullptr;
    GtkWidget* matchView = nullptr;
    GtkWidget* info = nullptr;
    GtkWidget* coverImg = nullptr;
    GtkWidget* optAlbum = nullptr;
    GtkWidget* optTitle = nullptr;
    GtkWidget* optArtist = nullptr;
    GtkWidget* optTrack = nullptr;
    GtkWidget* optIds = nullptr;
    GtkWidget* optCover = nullptr;
    GtkWidget* optZeros = nullptr;
    GtkWidget* okButton = nullptr;
    GtkWidget* nextButton = nullptr;
};

void setStatus(TsState& s, const std::string& t) {
    if (s.alive) gtk_label_set_text(GTK_LABEL(s.status), t.c_str());
}

void fillMatch(TsState& s) {
    gtk_list_store_clear(s.matchStore);
    size_t rows = std::max(s.release.tracks.size(), s.fileOrder.size());
    for (size_t i = 0; i < rows; i++) {
        std::string rt, len, file;
        if (i < s.release.tracks.size()) {
            const auto& t = s.release.tracks[i];
            rt = (s.release.discCount > 1 ? std::to_string(t.disc) + "-" : "") + t.position + ". " + t.title;
            if (!t.artist.empty() && t.artist != s.release.artist) rt += " (" + t.artist + ")";
            len = t.length > 0 ? fmtDuration(t.length) : "";
        }
        std::string flen;
        if (i < s.fileOrder.size() && s.fileOrder[i] >= 0) {
            const Track* f = s.files[size_t(s.fileOrder[i])];
            file = baseName(f->path);
            flen = fmtDuration(f->info.length);
        }
        gtk_list_store_insert_with_values(s.matchStore, nullptr, -1, 0, rt.c_str(), 1, len.c_str(), 2, file.c_str(), 3, flen.c_str(), -1);
    }
}

void showRelease(TsState& s) {
    const TsRelease& r = s.release;
    std::string info = r.artist + " - " + r.title + "\n";
    std::vector<std::string> parts;
    for (const auto& x : {r.date, r.country, r.format, r.label, r.catalog, r.barcode})
        if (!x.empty()) parts.push_back(x);
    info += join(parts, " · ") + "\n" + std::to_string(r.trackCount) + " tracks";
    if (r.albumFields.has("GENRE")) info += " · " + join(*r.albumFields.values("GENRE"), ", ");
    info += "\n" + r.url;
    gtk_label_set_text(GTK_LABEL(s.info), info.c_str());
    // Match tracks: by track numbers when the files have them, else in list order.
    std::vector<const Track*> cf(s.files.begin(), s.files.end());
    auto m = matchTracks(r, cf);
    s.fileOrder.assign(std::max(r.tracks.size(), s.files.size()), -1);
    std::vector<bool> used(s.files.size(), false);
    for (size_t f = 0; f < m.size(); f++)
        if (m[f] >= 0 && size_t(m[f]) < s.fileOrder.size()) {
            s.fileOrder[size_t(m[f])] = int(f);
            used[f] = true;
        }
    // Files without a release track go to the end.
    size_t slot = r.tracks.size();
    for (size_t f = 0; f < s.files.size(); f++)
        if (!used[f]) {
            while (slot < s.fileOrder.size() && s.fileOrder[slot] >= 0) slot++;
            if (slot >= s.fileOrder.size()) s.fileOrder.push_back(int(f));
            else s.fileOrder[slot] = int(f);
        }
    fillMatch(s);
    gtk_image_set_from_icon_name(GTK_IMAGE(s.coverImg), "image-loading", GTK_ICON_SIZE_DIALOG);
    gtk_stack_set_visible_child_name(GTK_STACK(s.stack), "review");
    gtk_widget_set_sensitive(s.okButton, TRUE);
    gtk_widget_set_sensitive(s.nextButton, FALSE);
}

void loadCover(std::shared_ptr<TsState> sp) {
    if (!checked(sp->optCover)) return;
    if (gOffscreen) {  // no network in self-tests and screenshots
        gtk_image_set_from_icon_name(GTK_IMAGE(sp->coverImg), "image-x-generic", GTK_ICON_SIZE_DIALOG);
        gtk_widget_set_tooltip_text(sp->coverImg, "No cover");
        return;
    }
    auto r = sp->release;
    auto cfg = sp->cfg;
    auto pic = std::make_shared<Picture>();
    auto ok = std::make_shared<bool>(false);
    auto err = std::make_shared<std::string>();
    runAsync([r, cfg, pic, ok, err] {
                 *ok = tsCover(r, cfg, *pic, *err);
             },
             [sp, pic, ok, err] {
                 if (!sp->alive) return;
                 sp->haveCover = *ok;
                 if (*ok) {
                     sp->cover = *pic;
                     GdkPixbufLoader* l = gdk_pixbuf_loader_new();
                     gdk_pixbuf_loader_write(l, reinterpret_cast<const guchar*>(pic->data.data()), pic->data.size(), nullptr);
                     gdk_pixbuf_loader_close(l, nullptr);
                     GdkPixbuf* pb = gdk_pixbuf_loader_get_pixbuf(l);
                     if (pb) {
                         int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
                         double sc = 160.0 / std::max(1, std::max(w, h));
                         GdkPixbuf* sm = gdk_pixbuf_scale_simple(pb, std::max(1, int(w * sc)), std::max(1, int(h * sc)), GDK_INTERP_BILINEAR);
                         gtk_image_set_from_pixbuf(GTK_IMAGE(sp->coverImg), sm);
                         g_object_unref(sm);
                         gtk_widget_set_tooltip_text(sp->coverImg, (std::to_string(w) + "x" + std::to_string(h)).c_str());
                     }
                     g_object_unref(l);
                 } else {
                     gtk_image_set_from_icon_name(GTK_IMAGE(sp->coverImg), "image-missing", GTK_ICON_SIZE_DIALOG);
                     gtk_widget_set_tooltip_text(sp->coverImg, err->empty() ? "No cover" : err->c_str());
                 }
             });
}

void openRelease(App& app, std::shared_ptr<TsState> sp, int row) {
    if (row < 0 || size_t(row) >= sp->results.size()) return;
    TsRelease base = sp->results[size_t(row)];
    if (!base.tracks.empty()) {
        sp->release = base;
        showRelease(*sp);
        loadCover(sp);
        return;
    }
    setStatus(*sp, "Retrieving metadata from " + std::string(tagSourceName(sp->src)) + " ...");
    gtk_widget_set_sensitive(sp->nextButton, FALSE);
    auto res = std::make_shared<TsRelease>();
    auto err = std::make_shared<std::string>();
    auto ok = std::make_shared<bool>(false);
    TagSource src = sp->src;
    TsConfig cfg = sp->cfg;
    std::string id = base.id;
    App* a = &app;
    runAsync([src, cfg, id, res, err, ok] {
                 *ok = gTsReleaseOverride ? gTsReleaseOverride(int(src), id, *res, *err) : tsRelease(src, cfg, id, *res, *err);
             },
             [a, sp, res, err, ok, base] {
                 if (!sp->alive) return;
                 gtk_widget_set_sensitive(sp->nextButton, TRUE);
                 if (!*ok) {
                     setStatus(*sp, *err);
                     errorDialog(GTK_WINDOW(sp->win), *err);
                     return;
                 }
                 sp->release = *res;
                 if (sp->release.coverUrl.empty()) sp->release.coverUrl = base.coverUrl;
                 setStatus(*sp, "");
                 showRelease(*sp);
                 loadCover(sp);
                 (void)a;
             });
}

void doSearch(App& app, std::shared_ptr<TsState> sp) {
    std::string artist = entryText(sp->artist), album = entryText(sp->album);
    setStatus(*sp, "Retrieving search results from " + std::string(tagSourceName(sp->src)) + " ...");
    gtk_list_store_clear(sp->resStore);
    auto res = std::make_shared<std::vector<TsRelease>>();
    auto err = std::make_shared<std::string>();
    auto ok = std::make_shared<bool>(false);
    TagSource src = sp->src;
    TsConfig cfg = sp->cfg;
    App* a = &app;
    runAsync([src, cfg, artist, album, res, err, ok] {
                 *ok = gTsSearchOverride ? gTsSearchOverride(int(src), artist, album, *res, *err) : tsSearch(src, cfg, artist, album, *res, *err);
             },
             [a, sp, res, err, ok] {
                 if (!sp->alive) return;
                 if (!*ok) {
                     setStatus(*sp, *err);
                     return;
                 }
                 sp->results = *res;
                 for (const auto& r : sp->results)
                     gtk_list_store_insert_with_values(sp->resStore, nullptr, -1, 0, r.artist.c_str(), 1, r.title.c_str(), 2, r.year().c_str(), 3,
                                                       r.format.c_str(), 4, r.country.c_str(), 5,
                                                       r.trackCount ? std::to_string(r.trackCount).c_str() : "", 6,
                                                       (r.label + (r.catalog.empty() ? "" : " " + r.catalog)).c_str(), -1);
                 setStatus(*sp, sp->results.empty() ? "Sorry, no entries are matching your search criteria."
                                                     : std::to_string(sp->results.size()) + " search results from " + tagSourceName(sp->src));
                 if (!sp->results.empty()) {
                     GtkTreePath* p = gtk_tree_path_new_from_indices(0, -1);
                     gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(sp->resView)), p);
                     gtk_tree_path_free(p);
                 }
                 // A direct id/URL lookup goes straight to the review.
                 if (sp->results.size() == 1 && !sp->results[0].tracks.empty()) openRelease(*a, sp, 0);
             });
}

int selRow(GtkWidget* tv) {
    GtkTreeModel* m;
    GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) return -1;
    GtkTreePath* p = gtk_tree_model_get_path(m, &it);
    int i = gtk_tree_path_get_indices(p)[0];
    gtk_tree_path_free(p);
    return i;
}

GtkWidget* listView(GtkListStore* st, const std::vector<const char*>& cols, int expandCol) {
    GtkWidget* tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    for (size_t i = 0; i < cols.size(); i++) {
        GtkCellRenderer* r = gtk_cell_renderer_text_new();
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
        GtkTreeViewColumn* c = gtk_tree_view_column_new_with_attributes(cols[i], r, "text", int(i), nullptr);
        gtk_tree_view_column_set_resizable(c, TRUE);
        if (int(i) == expandCol || (expandCol == -2 && (i == 0 || i == 2))) gtk_tree_view_column_set_expand(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    return tv;
}

}  // namespace

void showTagSource(App& app, int source) {
    auto files = app.selected();
    if (files.empty()) files = app.all();
    if (files.empty()) {
        app.setStatus("Please select the files of one album first.");
        return;
    }
    if (!app.maybeSavePanel()) return;
    auto sp = std::make_shared<TsState>();
    sp->src = source == 1 ? TagSource::Discogs : TagSource::MusicBrainz;
    sp->cfg.discogsToken = app.settings.discogsToken;
    sp->cfg.mbCoverSize = app.settings.mbCoverSize;
    sp->files = files;
    std::string title = std::string("Tag Sources - ") + tagSourceName(sp->src);
    GtkWidget* w = dialogWindow(GTK_WINDOW(app.window), title, 900, 600);
    sp->win = w;
    app.dialogs["tag-sources"] = w;
    App* a = &app;
    auto* keep = new std::shared_ptr<TsState>(sp);
    g_object_set_data_full(G_OBJECT(w), "at-state", keep, [](gpointer p) {
        auto* k = static_cast<std::shared_ptr<TsState>*>(p);
        (*k)->alive = false;
        delete k;
    });
    connect(w, "destroy", [a] { a->dialogs.erase("tag-sources"); });
    GtkWidget* box = vbox(8, 12);
    sp->stack = gtk_stack_new();

    // Search page
    GtkWidget* sbox = vbox(8);
    GtkWidget* g = grid();
    std::string ar = files[0]->fields.first("ALBUMARTIST");
    if (ar.empty()) ar = files[0]->fields.first("ARTIST");
    sp->artist = entry(ar);
    sp->album = entry(files[0]->fields.first("ALBUM"));
    gtk_entry_set_placeholder_text(GTK_ENTRY(sp->album), sp->src == TagSource::Discogs ? "album, or a Discogs release URL / number"
                                                                                       : "album, or a MusicBrainz release URL / id");
    gridRow(g, 0, "Artist:", sp->artist);
    gridRow(g, 1, "Album:", sp->album, button("_Search", [a, sp] { doSearch(*a, sp); }));
    connect(sp->artist, "activate", [a, sp] { doSearch(*a, sp); });
    connect(sp->album, "activate", [a, sp] { doSearch(*a, sp); });
    gtk_box_pack_start(GTK_BOX(sbox), g, FALSE, FALSE, 0);
    sp->resStore = gtk_list_store_new(7, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    sp->resView = listView(sp->resStore, {"Artist", "Title", "Year", "Format", "Country", "Tracks", "Label"}, 1);
    g_object_unref(sp->resStore);
    gtk_box_pack_start(GTK_BOX(sbox), scrolled(sp->resView, 300), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(sbox),
                       label(std::to_string(files.size()) + (app.selected().empty() ? " files in the list" : " selected files") +
                                 " will be tagged. Double click or Next opens a release.",
                             true),
                       FALSE, FALSE, 0);
    gtk_stack_add_named(GTK_STACK(sp->stack), sbox, "search");

    // Review page
    GtkWidget* rbox = hbox(10);
    GtkWidget* left = vbox(6);
    sp->info = label("");
    gtk_label_set_selectable(GTK_LABEL(sp->info), TRUE);
    gtk_widget_set_can_focus(sp->info, FALSE);  // selectable by mouse, but don't select all on open
    gtk_label_set_line_wrap(GTK_LABEL(sp->info), TRUE);
    gtk_box_pack_start(GTK_BOX(left), sp->info, FALSE, FALSE, 0);
    sp->matchStore = gtk_list_store_new(4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    sp->matchView = listView(sp->matchStore, {"Release track", "Length", "File", "Length"}, -2);
    g_object_unref(sp->matchStore);
    gtk_box_pack_start(GTK_BOX(left), scrolled(sp->matchView, 260), TRUE, TRUE, 0);
    GtkWidget* mb = hbox(4);
    gtk_box_pack_start(GTK_BOX(mb), label("Move the selected file:", true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mb), iconButton("go-up", "Move file up", [sp] {
                           int i = selRow(sp->matchView);
                           if (i <= 0 || size_t(i) >= sp->fileOrder.size()) return;
                           std::swap(sp->fileOrder[size_t(i)], sp->fileOrder[size_t(i - 1)]);
                           fillMatch(*sp);
                           GtkTreePath* p = gtk_tree_path_new_from_indices(i - 1, -1);
                           gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(sp->matchView)), p);
                           gtk_tree_path_free(p);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mb), iconButton("go-down", "Move file down", [sp] {
                           int i = selRow(sp->matchView);
                           if (i < 0 || size_t(i + 1) >= sp->fileOrder.size()) return;
                           std::swap(sp->fileOrder[size_t(i)], sp->fileOrder[size_t(i + 1)]);
                           fillMatch(*sp);
                           GtkTreePath* p = gtk_tree_path_new_from_indices(i + 1, -1);
                           gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(sp->matchView)), p);
                           gtk_tree_path_free(p);
                       }),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), mb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rbox), left, TRUE, TRUE, 0);
    GtkWidget* right = vbox(6);
    sp->coverImg = gtk_image_new_from_icon_name("image-x-generic", GTK_ICON_SIZE_DIALOG);
    gtk_widget_set_size_request(sp->coverImg, 160, 160);
    gtk_box_pack_start(GTK_BOX(right), sp->coverImg, FALSE, FALSE, 0);
    sp->optAlbum = check("_Album, album artist, year, genre, label", true);
    sp->optTitle = check("_Titles", true);
    sp->optArtist = check("Track a_rtists", true);
    sp->optTrack = check("Track and _disc numbers", true);
    sp->optIds = check("Release _IDs (MusicBrainz / Discogs)", true);
    sp->optCover = check("_Cover", app.settings.tsWriteCover && httpAvailable());
    sp->optZeros = check("Leading _zeros for track numbers", false);
    for (auto* c : {sp->optAlbum, sp->optTitle, sp->optArtist, sp->optTrack, sp->optIds, sp->optCover, sp->optZeros})
        gtk_box_pack_start(GTK_BOX(right), c, FALSE, FALSE, 0);
    onToggled(sp->optCover, [sp] {
        if (checked(sp->optCover) && !sp->haveCover && !sp->release.id.empty()) loadCover(sp);
    });
    gtk_box_pack_start(GTK_BOX(rbox), right, FALSE, FALSE, 0);
    gtk_stack_add_named(GTK_STACK(sp->stack), rbox, "review");
    gtk_box_pack_start(GTK_BOX(box), sp->stack, TRUE, TRUE, 0);
    sp->status = label("", true);
    gtk_label_set_ellipsize(GTK_LABEL(sp->status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), sp->status, FALSE, FALSE, 0);

    GtkWidget* back = button("< _Back", [sp] {
        gtk_stack_set_visible_child_name(GTK_STACK(sp->stack), "search");
        gtk_widget_set_sensitive(sp->okButton, FALSE);
        gtk_widget_set_sensitive(sp->nextButton, TRUE);
    });
    sp->nextButton = button("_Next >", [a, sp] { openRelease(*a, sp, selRow(sp->resView)); });
    sp->okButton = button("_OK", [a, sp, w] {
        TsApply opt;
        opt.album = checked(sp->optAlbum);
        opt.title = checked(sp->optTitle);
        opt.artist = checked(sp->optArtist);
        opt.track = checked(sp->optTrack);
        opt.ids = checked(sp->optIds);
        opt.leadingZeros = checked(sp->optZeros);
        bool cover = checked(sp->optCover) && sp->haveCover;
        a->settings.tsWriteCover = checked(sp->optCover);
        std::vector<Track*> touched;
        for (size_t row = 0; row < sp->fileOrder.size(); row++) {
            int f = sp->fileOrder[row];
            if (f < 0 || row >= sp->release.tracks.size()) continue;
            Track* t = sp->files[size_t(f)];
            applyRelease(sp->release, row, *t, opt);
            if (cover) {
                t->pictures.erase(std::remove_if(t->pictures.begin(), t->pictures.end(), [](const Picture& p) { return p.type == 3; }),
                                  t->pictures.end());
                t->pictures.insert(t->pictures.begin(), sp->cover);
            }
            touched.push_back(t);
        }
        gtk_widget_destroy(w);
        a->writeTracks(touched, tagSourceName(sp->src));
        a->panelFromSelection();
    });
    gtk_widget_set_sensitive(sp->okButton, FALSE);
    gtk_box_pack_end(GTK_BOX(box), buttonRow({back, sp->nextButton, button("_Cancel", [w] { gtk_widget_destroy(w); }), sp->okButton}),
                     FALSE, FALSE, 0);
    // Double click on a result = Next.
    GtkWidget* nextB = sp->nextButton;
    g_signal_connect(sp->resView, "row-activated", G_CALLBACK(+[](GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, gpointer d) {
                         gtk_button_clicked(GTK_BUTTON(d));
                     }),
                     nextB);
    gtk_container_add(GTK_CONTAINER(w), box);
    gtk_widget_show_all(w);
    gtk_stack_set_visible_child_name(GTK_STACK(sp->stack), "search");
    if (!httpAvailable() && !gTsSearchOverride) setStatus(*sp, "This build has no network support (built without libcurl).");
    else if (!entryText(sp->album).empty() || !entryText(sp->artist).empty()) doSearch(app, sp);
}

}  // namespace atgui
