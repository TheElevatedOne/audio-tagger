#include "tagsources.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

#include "fetch.hpp"
#include "script.hpp"
#include "textutil.hpp"

namespace at {

using json = nlohmann::json;

const char* tagSourceName(TagSource s) { return s == TagSource::Discogs ? "Discogs" : "MusicBrainz"; }

namespace {

std::string js(const json& j, const char* k) {
    if (!j.is_object()) return "";
    auto it = j.find(k);
    if (it == j.end() || it->is_null()) return "";
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    if (it->is_number()) return std::to_string(it->get<double>());
    return "";
}

std::string mbCredit(const json& j) {
    std::string out;
    auto it = j.find("artist-credit");
    if (it == j.end() || !it->is_array()) return out;
    for (const auto& c : *it) out += js(c, "name") + js(c, "joinphrase");
    return out;
}

std::vector<std::string> mbCreditIds(const json& j) {
    std::vector<std::string> out;
    auto it = j.find("artist-credit");
    if (it == j.end() || !it->is_array()) return out;
    for (const auto& c : *it)
        if (c.contains("artist")) out.push_back(js(c["artist"], "id"));
    return out;
}

const char* kMb = "https://musicbrainz.org/ws/2/";
const int kMbInterval = 1100;
const int kDiscogsInterval = 1100;

// "Artist (2)" -> "Artist", "Name*" -> "Name" (Discogs name variations).
std::string discogsName(std::string n) {
    n = regexReplace(n, "\\s*\\(\\d+\\)$", "", false, nullptr);
    while (!n.empty() && n.back() == '*') n.pop_back();
    return trim(n);
}

std::string discogsArtists(const json& arr) {
    std::string out;
    if (!arr.is_array()) return out;
    for (size_t i = 0; i < arr.size(); i++) {
        std::string n = js(arr[i], "anv");
        if (n.empty()) n = js(arr[i], "name");
        out += discogsName(n);
        std::string join = js(arr[i], "join");
        if (i + 1 < arr.size()) {
            if (join.empty() || join == ",") out += join.empty() ? ", " : ", ";
            else out += " " + join + " ";
        }
    }
    return out;
}

double parseDuration(const std::string& d) {
    auto parts = split(d, ":");
    double s = 0;
    for (const auto& p : parts) s = s * 60 + double(leadingInt(p, 0));
    return s;
}

// Extracts a MusicBrainz release id (UUID) or Discogs release number from a URL or plain id.
std::string mbIdFrom(const std::string& s) {
    std::string t = trim(s);
    std::string re = "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}";
    if (!regexMatch(t, re, true)) return "";
    // Find the UUID substring.
    for (size_t i = 0; i + 36 <= t.size(); i++)
        if (regexMatch(t.substr(i, 36), "^" + re + "$", true)) return asciiLower(t.substr(i, 36));
    return "";
}

std::string discogsIdFrom(const std::string& s) {
    std::string t = trim(s);
    if (isNumber(t)) return t;
    size_t p = t.find("/release/");
    if (p == std::string::npos) {
        if (startsWith(asciiLower(t), "r") && isNumber(t.substr(1))) return t.substr(1);
        return "";
    }
    long long id = leadingInt(t.substr(p + 9), 0);
    return id > 0 ? std::to_string(id) : "";
}

}  // namespace

bool parseMbSearch(const std::string& text, std::vector<TsRelease>& out, std::string& err) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        err = "Invalid answer from MusicBrainz";
        return false;
    }
    for (const auto& r : j.value("releases", json::array())) {
        TsRelease x;
        x.source = "MusicBrainz";
        x.id = js(r, "id");
        x.title = js(r, "title");
        x.artist = mbCredit(r);
        x.date = js(r, "date");
        x.country = js(r, "country");
        x.barcode = js(r, "barcode");
        x.trackCount = int(leadingInt(js(r, "track-count"), 0));
        std::vector<std::string> fmts;
        for (const auto& m : r.value("media", json::array())) {
            std::string f = js(m, "format");
            if (!f.empty() && std::find(fmts.begin(), fmts.end(), f) == fmts.end()) fmts.push_back(f);
        }
        x.discCount = std::max<int>(1, int(r.value("media", json::array()).size()));
        x.format = (x.discCount > 1 ? std::to_string(x.discCount) + "x" : "") + join(fmts, ", ");
        for (const auto& li : r.value("label-info", json::array())) {
            if (x.label.empty() && li.contains("label") && li["label"].is_object()) x.label = js(li["label"], "name");
            if (x.catalog.empty()) x.catalog = js(li, "catalog-number");
        }
        x.url = "https://musicbrainz.org/release/" + x.id;
        out.push_back(std::move(x));
    }
    return true;
}

bool parseMbRelease(const std::string& text, TsRelease& x, std::string& err) {
    json r = json::parse(text, nullptr, false);
    if (r.is_discarded() || !r.is_object() || !r.contains("id")) {
        err = "Invalid answer from MusicBrainz";
        return false;
    }
    x = TsRelease();
    x.source = "MusicBrainz";
    x.id = js(r, "id");
    x.title = js(r, "title");
    x.artist = mbCredit(r);
    x.date = js(r, "date");
    x.country = js(r, "country");
    x.barcode = js(r, "barcode");
    x.url = "https://musicbrainz.org/release/" + x.id;
    for (const auto& li : r.value("label-info", json::array())) {
        if (x.label.empty() && li.contains("label") && li["label"].is_object()) x.label = js(li["label"], "name");
        if (x.catalog.empty()) x.catalog = js(li, "catalog-number");
    }
    Fields& a = x.albumFields;
    a.set("MUSICBRAINZ_ALBUMID", x.id);
    auto aids = mbCreditIds(r);
    if (!aids.empty()) a.setValues("MUSICBRAINZ_ALBUMARTISTID", aids);
    a.set("RELEASECOUNTRY", x.country);
    a.set("BARCODE", x.barcode);
    a.set("LABEL", x.label);
    a.set("CATALOGNUMBER", x.catalog);
    a.set("RELEASESTATUS", asciiLower(js(r, "status")));
    a.set("SCRIPT", r.contains("text-representation") ? js(r["text-representation"], "script") : "");
    a.set("ASIN", js(r, "asin"));
    std::vector<std::string> genres;
    auto addGenres = [&](const json& o) {
        std::vector<std::pair<long long, std::string>> g;
        for (const auto& x2 : o.value("genres", json::array())) g.push_back({x2.value("count", 0LL), js(x2, "name")});
        std::sort(g.begin(), g.end(), [](const auto& p, const auto& q2) { return p.first > q2.first; });
        for (const auto& [c, n] : g)
            if (genres.size() < 3 && !n.empty()) genres.push_back(capsMixed(n));
    };
    addGenres(r);
    if (r.contains("release-group") && r["release-group"].is_object()) {
        const auto& rg = r["release-group"];
        a.set("MUSICBRAINZ_RELEASEGROUPID", js(rg, "id"));
        a.set("RELEASETYPE", asciiLower(js(rg, "primary-type")));
        std::string first = js(rg, "first-release-date");
        if (!first.empty()) a.set("ORIGYEAR", first.substr(0, 4));
        if (genres.empty()) addGenres(rg);
    }
    if (!genres.empty()) a.setValues("GENRE", genres);
    auto media = r.value("media", json::array());
    x.discCount = std::max<int>(1, int(media.size()));
    std::vector<std::string> fmts;
    int disc = 0;
    for (const auto& m : media) {
        disc++;
        int discNo = int(leadingInt(js(m, "position"), disc));
        std::string f = js(m, "format");
        if (!f.empty() && std::find(fmts.begin(), fmts.end(), f) == fmts.end()) fmts.push_back(f);
        for (const auto& t : m.value("tracks", json::array())) {
            TsTrack tr;
            tr.disc = discNo;
            tr.position = js(t, "number");
            if (tr.position.empty()) tr.position = js(t, "position");
            tr.title = js(t, "title");
            tr.artist = mbCredit(t);
            tr.length = leadingInt(js(t, "length"), 0) / 1000.0;
            tr.extra.set("MUSICBRAINZ_RELEASETRACKID", js(t, "id"));
            if (t.contains("recording") && t["recording"].is_object()) {
                const auto& rec = t["recording"];
                tr.extra.set("MUSICBRAINZ_TRACKID", js(rec, "id"));
                if (tr.title.empty()) tr.title = js(rec, "title");
                if (tr.artist.empty()) tr.artist = mbCredit(rec);
                if (tr.length == 0) tr.length = leadingInt(js(rec, "length"), 0) / 1000.0;
                std::vector<std::string> isrcs;
                for (const auto& i : rec.value("isrcs", json::array()))
                    if (i.is_string()) isrcs.push_back(i.get<std::string>());
                if (!isrcs.empty()) tr.extra.setValues("ISRC", isrcs);
                auto ids = mbCreditIds(rec);
                if (!ids.empty()) tr.extra.setValues("MUSICBRAINZ_ARTISTID", ids);
            }
            auto tids = mbCreditIds(t);
            if (!tids.empty()) tr.extra.setValues("MUSICBRAINZ_ARTISTID", tids);
            x.tracks.push_back(std::move(tr));
        }
    }
    x.format = (x.discCount > 1 ? std::to_string(x.discCount) + "x" : "") + join(fmts, ", ");
    a.set("MEDIA", join(fmts, ", "));
    x.trackCount = int(x.tracks.size());
    bool front = r.contains("cover-art-archive") && r["cover-art-archive"].value("front", false);
    if (front) x.coverUrl = "https://coverartarchive.org/release/" + x.id + "/front";
    return true;
}

bool parseDiscogsSearch(const std::string& text, std::vector<TsRelease>& out, std::string& err) {
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        err = "Invalid answer from Discogs";
        return false;
    }
    if (j.contains("message") && !j.contains("results")) {
        err = "Discogs: " + js(j, "message");
        return false;
    }
    for (const auto& r : j.value("results", json::array())) {
        TsRelease x;
        x.source = "Discogs";
        x.id = js(r, "id");
        std::string t = js(r, "title");  // "Artist - Title"
        size_t sep = t.find(" - ");
        if (sep != std::string::npos) {
            x.artist = discogsName(t.substr(0, sep));
            x.title = t.substr(sep + 3);
        } else {
            x.title = t;
        }
        x.date = js(r, "year");
        x.country = js(r, "country");
        std::vector<std::string> fm;
        for (const auto& f : r.value("format", json::array()))
            if (f.is_string()) fm.push_back(f.get<std::string>());
        x.format = join(fm, ", ");
        auto labels = r.value("label", json::array());
        if (!labels.empty() && labels[0].is_string()) x.label = labels[0].get<std::string>();
        x.catalog = js(r, "catno");
        x.coverUrl = js(r, "cover_image");
        x.url = "https://www.discogs.com/release/" + x.id;
        out.push_back(std::move(x));
    }
    return true;
}

bool parseDiscogsRelease(const std::string& text, TsRelease& x, std::string& err) {
    json r = json::parse(text, nullptr, false);
    if (r.is_discarded() || !r.is_object() || !r.contains("id")) {
        err = r.is_object() && r.contains("message") ? "Discogs: " + js(r, "message") : "Invalid answer from Discogs";
        return false;
    }
    x = TsRelease();
    x.source = "Discogs";
    x.id = js(r, "id");
    x.title = js(r, "title");
    x.artist = discogsArtists(r.value("artists", json::array()));
    x.date = js(r, "released");
    if (x.date.empty() || x.date.substr(0, 4) == "0000") x.date = js(r, "year");
    if (x.date == "0") x.date.clear();
    x.country = js(r, "country");
    x.url = js(r, "uri");
    if (x.url.empty()) x.url = "https://www.discogs.com/release/" + x.id;
    auto labels = r.value("labels", json::array());
    if (!labels.empty()) {
        x.label = discogsName(js(labels[0], "name"));
        x.catalog = js(labels[0], "catno");
    }
    std::vector<std::string> fm;
    for (const auto& f : r.value("formats", json::array())) {
        std::string s = js(f, "name");
        std::string q = js(f, "qty");
        if (!q.empty() && q != "1") s = q + "x" + s;
        if (!s.empty()) fm.push_back(s);
    }
    x.format = join(fm, ", ");
    for (const auto& id : r.value("identifiers", json::array()))
        if (js(id, "type") == "Barcode" && x.barcode.empty()) x.barcode = replaceAll(js(id, "value"), " ", "");
    Fields& a = x.albumFields;
    a.set("DISCOGS_RELEASE_ID", x.id);
    a.set("DISCOGS_MASTER_RELEASE_ID", js(r, "master_id") == "0" ? "" : js(r, "master_id"));
    a.set("LABEL", x.label);
    a.set("CATALOGNUMBER", x.catalog);
    a.set("RELEASECOUNTRY", x.country);
    a.set("BARCODE", x.barcode);
    a.set("MEDIA", x.format);
    std::vector<std::string> genres, styles;
    for (const auto& g : r.value("genres", json::array()))
        if (g.is_string()) genres.push_back(g.get<std::string>());
    for (const auto& g : r.value("styles", json::array()))
        if (g.is_string()) styles.push_back(g.get<std::string>());
    if (!genres.empty()) a.setValues("GENRE", genres);
    if (!styles.empty()) a.setValues("STYLE", styles);
    for (const auto& img : r.value("images", json::array())) {
        if (js(img, "type") == "primary") {
            x.coverUrl = js(img, "uri");
            break;
        }
    }
    if (x.coverUrl.empty()) {
        auto imgs = r.value("images", json::array());
        if (!imgs.empty()) x.coverUrl = js(imgs[0], "uri");
    }
    // Tracks: positions like "1", "A1", "1-3", "CD2-05"; headings are skipped.
    std::vector<std::function<void(const json&)>> walk(1);
    int discGuess = 1;
    std::string lastSide;
    walk[0] = [&](const json& list) {
        for (const auto& t : list) {
            std::string type = js(t, "type_");
            if (type == "heading") continue;
            if (type == "index") {
                walk[0](t.value("sub_tracks", json::array()));
                continue;
            }
            TsTrack tr;
            tr.position = js(t, "position");
            tr.title = js(t, "title");
            tr.artist = discogsArtists(t.value("artists", json::array()));
            tr.length = parseDuration(js(t, "duration"));
            // Disc from "2-05" or "CD2-05".
            size_t dash = tr.position.find('-');
            if (dash != std::string::npos) {
                std::string d = tr.position.substr(0, dash);
                size_t k = 0;
                while (k < d.size() && !(d[k] >= '0' && d[k] <= '9')) k++;
                tr.disc = int(leadingInt(d.substr(k), discGuess));
                tr.position = tr.position.substr(dash + 1);
            } else if (tr.position.find('.') != std::string::npos) {
                tr.disc = int(leadingInt(tr.position, 1));
                tr.position = tr.position.substr(tr.position.find('.') + 1);
            } else {
                tr.disc = 1;
            }
            discGuess = tr.disc;
            x.tracks.push_back(std::move(tr));
        }
    };
    walk[0](r.value("tracklist", json::array()));
    int maxDisc = 1;
    for (const auto& t : x.tracks) maxDisc = std::max(maxDisc, t.disc);
    x.discCount = maxDisc;
    x.trackCount = int(x.tracks.size());
    return true;
}

bool tsSearch(TagSource src, const TsConfig& cfg, const std::string& artist, const std::string& album,
              std::vector<TsRelease>& results, std::string& err) {
    results.clear();
    std::string body;
    if (src == TagSource::MusicBrainz) {
        std::string id = mbIdFrom(album);
        if (!id.empty()) {
            TsRelease r;
            if (!tsRelease(src, cfg, id, r, err)) return false;
            results.push_back(r);
            return true;
        }
        auto esc = [](const std::string& s) {
            std::string o;
            for (char c : s) {
                if (std::string("+-&|!(){}[]^\"~*?:\\/").find(c) != std::string::npos) o += '\\';
                o += c;
            }
            return o;
        };
        std::string q;
        if (!trim(album).empty()) q += "release:(" + esc(trim(album)) + ")";
        if (!trim(artist).empty()) q += std::string(q.empty() ? "" : " AND ") + "artist:(" + esc(trim(artist)) + ")";
        if (q.empty()) {
            err = "Please enter an artist or an album.";
            return false;
        }
        std::string url = std::string(kMb) + "release/?fmt=json&limit=50&query=" + urlEncode(q);
        if (!httpGet(url, body, err, {"Accept: application/json"}, kMbInterval)) return false;
        return parseMbSearch(body, results, err);
    }
    std::string id = discogsIdFrom(album);
    if (!id.empty()) {
        TsRelease r;
        if (!tsRelease(src, cfg, id, r, err)) return false;
        results.push_back(r);
        return true;
    }
    if (cfg.discogsToken.empty()) {
        err = "Discogs search needs a personal access token (Options > Tag Sources). A Discogs release URL or id works "
              "without one.";
        return false;
    }
    std::string url = "https://api.discogs.com/database/search?type=release&per_page=50";
    if (!trim(artist).empty()) url += "&artist=" + urlEncode(trim(artist));
    if (!trim(album).empty()) url += "&release_title=" + urlEncode(trim(album));
    if (!httpGet(url, body, err, {"Authorization: Discogs token=" + cfg.discogsToken}, kDiscogsInterval)) return false;
    return parseDiscogsSearch(body, results, err);
}

bool tsRelease(TagSource src, const TsConfig& cfg, const std::string& id, TsRelease& r, std::string& err) {
    std::string body;
    if (src == TagSource::MusicBrainz) {
        std::string url = std::string(kMb) + "release/" + urlEncode(id) +
                          "?fmt=json&inc=recordings+artist-credits+labels+release-groups+genres+isrcs+media";
        if (!httpGet(url, body, err, {"Accept: application/json"}, kMbInterval)) return false;
        return parseMbRelease(body, r, err);
    }
    std::vector<std::string> h;
    if (!cfg.discogsToken.empty()) h.push_back("Authorization: Discogs token=" + cfg.discogsToken);
    if (!httpGet("https://api.discogs.com/releases/" + urlEncode(id), body, err, h, kDiscogsInterval)) return false;
    return parseDiscogsRelease(body, r, err);
}

bool tsCover(const TsRelease& r, const TsConfig& cfg, Picture& pic, std::string& err) {
    std::string url = r.coverUrl;
    if (r.source == "MusicBrainz") {
        url = "https://coverartarchive.org/release/" + r.id + "/front";
        if (cfg.mbCoverSize != "full" && !cfg.mbCoverSize.empty()) url += "-" + cfg.mbCoverSize;
    }
    if (url.empty()) {
        err = "No cover available";
        return false;
    }
    std::vector<std::string> h;
    if (r.source == "Discogs" && !cfg.discogsToken.empty()) h.push_back("Authorization: Discogs token=" + cfg.discogsToken);
    std::string data;
    if (!httpGet(url, data, err, h, 0)) return false;
    pic = Picture();
    pic.data = data;
    pic.mime = imageMime(data);
    pic.type = 3;
    int w, hh;
    if (!imageSize(data, w, hh) && pic.mime == "image/jpeg" && (data.size() < 3 || (unsigned char)data[0] != 0xFF)) {
        err = "The cover download is not an image";
        return false;
    }
    return true;
}

void applyRelease(const TsRelease& r, size_t idx, Track& t, const TsApply& opt) {
    if (opt.album) {
        t.fields.set("ALBUM", r.title);
        t.fields.set("ALBUMARTIST", r.artist);
        if (!r.date.empty()) t.fields.set("YEAR", r.date);
        for (const auto& f : r.albumFields.list()) {
            bool isId = startsWith(f.name, "MUSICBRAINZ_") || startsWith(f.name, "DISCOGS_");
            if (isId && !opt.ids) continue;
            t.fields.setValues(f.name, f.values);
        }
    }
    if (idx >= r.tracks.size()) return;
    const TsTrack& tr = r.tracks[idx];
    if (opt.title) t.fields.set("TITLE", tr.title);
    if (opt.artist) t.fields.set("ARTIST", tr.artist.empty() ? r.artist : tr.artist);
    if (opt.track) {
        int n = 0, total = 0;
        for (size_t i = 0; i < r.tracks.size(); i++) {
            if (r.tracks[i].disc != tr.disc) continue;
            total++;
            if (i <= idx) n++;
        }
        std::string num = std::to_string(n);
        if (opt.leadingZeros && num.size() < 2) num = "0" + num;
        t.fields.set("TRACK", num);
        t.fields.set("TOTALTRACKS", std::to_string(total));
        if (r.discCount > 1) {
            t.fields.set("DISCNUMBER", std::to_string(tr.disc));
            t.fields.set("TOTALDISCS", std::to_string(r.discCount));
        } else {
            t.fields.set("DISCNUMBER", "1");
            t.fields.set("TOTALDISCS", "1");
        }
    }
    for (const auto& f : tr.extra.list()) {
        bool isId = startsWith(f.name, "MUSICBRAINZ_") || startsWith(f.name, "DISCOGS_");
        if (isId && !opt.ids) continue;
        t.fields.setValues(f.name, f.values);
    }
}

std::vector<int> matchTracks(const TsRelease& r, const std::vector<const Track*>& files) {
    std::vector<int> out(files.size(), -1);
    // All files numbered: match by (disc, track).
    bool numbered = !files.empty();
    for (const Track* f : files)
        if (leadingInt(f->fields.first("TRACK"), 0) <= 0) numbered = false;
    if (numbered) {
        std::vector<bool> used(r.tracks.size(), false);
        for (size_t i = 0; i < files.size(); i++) {
            int disc = int(leadingInt(files[i]->fields.first("DISCNUMBER"), 1));
            int num = int(leadingInt(files[i]->fields.first("TRACK"), 0));
            int n = 0;
            int lastDisc = -1;
            for (size_t k = 0; k < r.tracks.size(); k++) {
                if (r.tracks[k].disc != lastDisc) {
                    n = 0;
                    lastDisc = r.tracks[k].disc;
                }
                n++;
                if (!used[k] && (r.discCount == 1 || r.tracks[k].disc == disc) && n == num) {
                    out[i] = int(k);
                    used[k] = true;
                    break;
                }
            }
        }
        bool all = std::all_of(out.begin(), out.end(), [](int x) { return x >= 0; });
        if (all) return out;
    }
    for (size_t i = 0; i < files.size(); i++) out[i] = i < r.tracks.size() ? int(i) : -1;
    return out;
}

}  // namespace at
