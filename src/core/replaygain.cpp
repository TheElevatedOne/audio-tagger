#include "replaygain.hpp"

#include <gio/gio.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "textutil.hpp"

namespace at {

std::string findRsgain() {
    char* p = g_find_program_in_path("rsgain");
    std::string out = p ? p : "";
    g_free(p);
    return out;
}

std::vector<ReplayGainGroup> replayGainGroups(const std::vector<const Track*>& tracks, ReplayGainOptions::Group by) {
    using G = ReplayGainOptions::Group;
    std::vector<ReplayGainGroup> out;
    if (by == G::None || by == G::All) {
        ReplayGainGroup g;
        g.album = by == G::All && tracks.size() > 0;
        for (const Track* t : tracks) g.files.push_back(t->path);
        if (!g.files.empty()) out.push_back(std::move(g));
        return out;
    }
    // Keep the order in which groups first appear, so progress follows the file list.
    std::map<std::string, size_t> index;
    for (const Track* t : tracks) {
        std::string key = dirName(t->path);
        std::string name = key;
        if (by == G::AlbumTag) {
            std::string album = t->fields.first("ALBUM");
            if (album.empty()) {
                // No album tag: a track on its own, never part of somebody else's album.
                ReplayGainGroup g;
                g.files.push_back(t->path);
                out.push_back(std::move(g));
                continue;
            }
            std::string artist = t->fields.first("ALBUMARTIST");
            // Two albums of the same name in different folders are different albums.
            key += '\n' + toLower(artist) + '\n' + toLower(album);
            name = artist.empty() ? album : artist + " - " + album;
        }
        auto it = index.find(key);
        if (it == index.end()) {
            it = index.emplace(key, out.size()).first;
            ReplayGainGroup g;
            g.name = name;
            out.push_back(std::move(g));
        }
        out[it->second].files.push_back(t->path);
    }
    for (auto& g : out) g.album = g.files.size() > 1;
    return out;
}

bool checkReplayGainOptions(const ReplayGainOptions& opt, std::string& err) {
    if (!(opt.target >= -30.0 && opt.target <= -5.0)) {
        err = "target loudness must be between -30 and -5 LUFS";
        return false;
    }
    if (opt.clip != 'n' && opt.clip != 'p' && opt.clip != 'a') {
        err = "clipping protection must be n (off), p (positive gains) or a (always)";
        return false;
    }
    if (!(opt.maxPeak >= -30.0 && opt.maxPeak <= 0.0)) {
        err = "max peak must be between -30 and 0 dB";
        return false;
    }
    if (opt.id3v2Version != 0 && opt.id3v2Version != 3 && opt.id3v2Version != 4) {
        err = "ID3v2 version must be 3 or 4";
        return false;
    }
    if (std::string("drsta").find(opt.opusMode) == std::string::npos) {
        err = "Opus mode must be d, r, s, t or a";
        return false;
    }
    return true;
}

static std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::vector<std::string> rsgainCommand(const std::string& program, const ReplayGainOptions& opt, ReplayGainMode mode,
                                       const ReplayGainGroup& group) {
    std::vector<std::string> a = {program, "custom", "-O"};
    if (mode == ReplayGainMode::Remove) {
        a.push_back("-s");
        a.push_back("d");
    } else {
        a.push_back("-s");
        a.push_back(mode == ReplayGainMode::Write ? "i" : "s");
        if (group.album) a.push_back("-a");
        a.push_back("-l");
        a.push_back(num(opt.target));
        a.push_back("-c");
        a.push_back(std::string(1, opt.clip));
        if (opt.clip != 'n' && opt.maxPeak != 0.0) {
            a.push_back("-m");
            a.push_back(num(opt.maxPeak));
        }
        if (opt.truePeak) a.push_back("-t");
        if (opt.skipExisting) a.push_back("-S");
        if (opt.lowercase) a.push_back("-L");
        if (opt.id3v2Version) {
            a.push_back("-I");
            a.push_back(std::to_string(opt.id3v2Version));
        }
        if (opt.opusMode != 'd') {
            a.push_back("-o");
            a.push_back(std::string(1, opt.opusMode));
        }
    }
    if (opt.keepFileTime) a.push_back("-p");
    // File names that start with '-' must not be read as options.
    a.push_back("--");
    a.insert(a.end(), group.files.begin(), group.files.end());
    return a;
}

std::vector<ReplayGainRow> parseRsgainOutput(const std::string& text) {
    std::vector<ReplayGainRow> rows;
    bool header = true;
    for (const std::string& raw : split(text, "\n")) {
        std::string line = raw;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::vector<std::string> c = split(line, "\t");
        if (header) {
            // "sep=\t" comes first with -O s; the column line starts with Filename.
            if (c.size() >= 4 && c[0] == "Filename") header = false;
            continue;
        }
        if (c.size() < 5) continue;
        ReplayGainRow r;
        r.path = c[0];
        r.album = c[0] == "Album";
        r.loudness = trim(c[1]);
        r.gain = trim(c[2]);
        r.peak = trim(c[3]);
        r.peakDb = trim(c[4]);
        r.clipAdjusted = c.size() > 6 && trim(c[6]) == "Y";
        rows.push_back(std::move(r));
    }
    return rows;
}

namespace {

struct RunResult {
    bool started = false;
    int status = -1;
    std::string out, err;
};

RunResult run(const std::vector<std::string>& argv, const std::atomic<bool>* cancel) {
    RunResult res;
    std::vector<const char*> cargv;
    for (const auto& s : argv) cargv.push_back(s.c_str());
    cargv.push_back(nullptr);
    GError* e = nullptr;
    GSubprocess* p = g_subprocess_newv(cargv.data(),
                                       GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE), &e);
    if (!p) {
        res.err = e ? e->message : "could not start rsgain";
        g_clear_error(&e);
        return res;
    }
    res.started = true;
    // The pipes are read on their own threads by communicate; a watcher ends rsgain on cancel.
    std::atomic<bool> finished{false};
    GThread* watcher = nullptr;
    struct Watch {
        GSubprocess* p;
        const std::atomic<bool>* cancel;
        std::atomic<bool>* finished;
    } w{p, cancel, &finished};
    if (cancel)
        watcher = g_thread_new("rsgain-cancel", [](gpointer d) -> gpointer {
            auto* w = static_cast<Watch*>(d);
            while (!w->finished->load()) {
                if (w->cancel->load()) {
                    g_subprocess_force_exit(w->p);
                    break;
                }
                g_usleep(50 * 1000);
            }
            return nullptr;
        }, &w);
    char *out = nullptr, *err = nullptr;
    g_subprocess_communicate_utf8(p, nullptr, nullptr, &out, &err, &e);
    finished = true;
    if (watcher) g_thread_join(watcher);
    if (out) res.out = out;
    if (err) res.err = err;
    g_free(out);
    g_free(err);
    if (e) {
        if (res.err.empty()) res.err = e->message;
        g_clear_error(&e);
    }
    res.status = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : -1;
    g_object_unref(p);
    return res;
}

// rsgain colours its messages; keep the text of the lines that report a failure.
std::string errorLines(const std::string& text) {
    std::string plain;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\x1b' && i + 1 < text.size() && text[i + 1] == '[') {
            while (i < text.size() && text[i] != 'm') i++;
            continue;
        }
        plain += text[i];
    }
    std::string out;
    for (const std::string& l : split(plain, "\n")) {
        std::string t = trim(l);
        if (t.rfind("[\xE2\x9C\x98]", 0) != 0) continue;  // [✘]
        t = trim(t.substr(5));
        if (!out.empty()) out += "; ";
        out += t;
    }
    return out;
}

}  // namespace

bool runReplayGain(const std::vector<ReplayGainGroup>& groups, const ReplayGainOptions& opt, ReplayGainMode mode,
                   ReplayGainReport& report, const std::function<void(size_t, size_t, const std::string&)>& progress,
                   const std::atomic<bool>* cancel) {
    std::string program = findRsgain();
    if (program.empty()) {
        report.errors.push_back("rsgain is not installed");
        return false;
    }
    std::string err;
    if (!checkReplayGainOptions(opt, err)) {
        report.errors.push_back(err);
        return false;
    }
    size_t total = 0, done = 0;
    for (const auto& g : groups) total += g.files.size();
    report.files = total;
    for (const auto& g : groups) {
        if (cancel && cancel->load()) break;
        if (progress) progress(done, total, g.name);
        RunResult r = run(rsgainCommand(program, opt, mode, g), cancel);
        if (cancel && cancel->load()) break;
        std::string what = g.name.empty() ? (g.files.size() == 1 ? baseName(g.files[0]) : "files") : g.name;
        if (!r.started || r.status != 0) {
            std::string why = errorLines(r.err);
            if (why.empty()) why = r.started ? "rsgain ended with status " + std::to_string(r.status) : r.err;
            report.errors.push_back(what + ": " + why);
        } else {
            // rsgain prints names as it was given them, in its own order: match rows to files by name.
            std::vector<ReplayGainRow> rows = parseRsgainOutput(r.out);
            for (auto& row : rows) {
                if (row.album) {
                    row.path = what;
                } else {
                    for (const auto& f : g.files)
                        if (f == row.path || baseName(f) == baseName(row.path)) {
                            row.path = f;
                            break;
                        }
                }
                report.rows.push_back(std::move(row));
            }
            std::string warn = errorLines(r.err);
            if (!warn.empty()) report.errors.push_back(what + ": " + warn);
            report.groupsDone++;
        }
        done += g.files.size();
    }
    if (progress) progress(done, total, "");
    return report.errors.empty() && !(cancel && cancel->load());
}

std::string replayGainSummary(const Fields& f) {
    std::string out;
    auto add = [&](const char* label, const char* field, const char* r128) {
        std::string v = f.first(field);
        if (v.empty()) {
            // Opus files may carry R128 gains instead: Q7.8 fixed point, relative to -23 LUFS.
            std::string q = f.first(r128);
            if (q.empty()) return;
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.2f dB (R128)", std::atof(q.c_str()) / 256.0);
            v = buf;
        }
        if (!out.empty()) out += ", ";
        out += std::string(label) + " " + v;
    };
    add("track", "REPLAYGAIN_TRACK_GAIN", "R128_TRACK_GAIN");
    add("album", "REPLAYGAIN_ALBUM_GAIN", "R128_ALBUM_GAIN");
    return out;
}

}  // namespace at
