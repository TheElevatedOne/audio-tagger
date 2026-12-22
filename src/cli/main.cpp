// atagctl: command line front end of Audio Tagger. Shares the settings, action groups and export
// templates of the GUI (~/.config/audio-tagger).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

#include "actions.hpp"
#include "convert.hpp"
#include "cover.hpp"
#include "demo.hpp"
#include "exporter.hpp"
#include "fetch.hpp"
#include "filter.hpp"
#include "playlist.hpp"
#include "script.hpp"
#include "replaygain.hpp"
#include "settings.hpp"
#include "tagsources.hpp"
#include "textutil.hpp"
#include "track.hpp"

using namespace at;

namespace {

const char* kUsage = R"(atagctl - tag editor for audio files (Audio Tagger)

Usage: atagctl <command> [options] FILE|DIR...
Directories are read recursively (--no-recurse to stop that). Format strings use the
Mp3tag syntax: %field%, %_info%, $function(...), 'literal' (see `atagctl functions`).

Reading:
  show FILE...                         fields, pictures and audio properties
  get -f FORMAT FILE...                print a format string for every file
  filter EXPR FILE...                  list the files matching a filter expression
  functions                            list scripting functions and info fields

Writing tags:
  set FIELD=VALUE... FILE...           set fields (FIELD= removes; A\\B gives two values)
  remove-tag [--types ID3v1,ID3v2,APE] FILE...
  tag-tag FIELD -f FORMAT FILE...      Tag - Tag: set FIELD from a format string
  from-filename -f PATTERN FILE...     Filename - Tag ("%artist% - %title%", "%album%\%track% %title%")
  textfile TEXT -f PATTERN FILE...     Text file - Tag: one line per file, in order
  number [--start N] [--zeros] [--total] [--continuous] [--disc] FILE...
                                       auto-numbering wizard (TRACK, optional DISCNUMBER per folder)
  action GROUP FILE...                 run an action group (.mta file or name, see `actions`)
  actions                              list action groups
  cover add IMAGE [--type N] [--replace] FILE...
  cover extract [-o NAME] FILE...      write the front cover next to the file (NAME without extension)
  cover remove FILE...

Renaming:
  rename -f FORMAT FILE...             Tag - Filename ('/' creates folders)
  rename-ff --old PATTERN --new PATTERN FILE...  Filename - Filename ("%1 - %2" -> "%2 - %1")

Export and playlists:
  export TEMPLATE -o OUT FILE...       export with an .mte template (file or name, see `templates`)
  templates                            list export templates
  playlist -o OUT.m3u8 FILE...         write an M3U playlist

ReplayGain (needs rsgain):
  replaygain [--group folder|tag|all|none] [--target LUFS] [--clip n|p|a] [--max-peak DB] [--true-peak]
             [--skip-existing] [--lowercase] [--opus-mode d|r|s|t|a] FILE...
                                       measure loudness and write ReplayGain 2.0 tags. --group says what one
                                       album is: each folder (default), the ALBUM tag, all files, or none
                                       (track gain only). With -n the files are measured but not changed
  replaygain --remove FILE...          delete the ReplayGain tags

Tag sources:
  search [--source musicbrainz|discogs] [--artist A] [--album B]
  apply [--source musicbrainz|discogs] RELEASE FILE... [--cover] [--zeros]
                                       write a release's tags to the files (in track order)

Other:
  demo DIR                             create a folder of small tagged demo files

Options:
  -n, --dry-run        show what would change without writing
  --no-recurse         do not descend into subdirectories
  --id3v2.4            write ID3v2.4 instead of ID3v2.3
  --id3v1 MODE         keep, write or remove ID3v1 tags in MP3 files
  --keep-time          preserve the file modification time
  --windows-safe       avoid \ : * ? " < > | in new file names
  --version, -h/--help
)";

struct Args {
    std::string cmd;
    std::vector<std::string> pos;
    std::map<std::string, std::string> opt;
    bool has(const std::string& k) const { return opt.count(k) > 0; }
    std::string get(const std::string& k, const std::string& d = "") const {
        auto it = opt.find(k);
        return it == opt.end() ? d : it->second;
    }
};

const std::vector<std::string> kValueOpts = {"-f", "--format", "-o", "--output", "--types", "--start", "--type",
                                             "--old",  "--new",   "--source", "--artist", "--album", "--id3v1",
                                             "--group", "--target", "--clip", "--max-peak", "--opus-mode"};

Args parseArgs(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        std::string s = argv[i];
        if (a.cmd.empty() && s[0] != '-') {
            a.cmd = s;
            continue;
        }
        if (s.size() > 1 && s[0] == '-' && !(s.size() > 1 && std::isdigit((unsigned char)s[1]))) {
            if (s == "--") {
                for (i++; i < argc; i++) a.pos.push_back(argv[i]);
                break;
            }
            bool takes = std::find(kValueOpts.begin(), kValueOpts.end(), s) != kValueOpts.end();
            if (takes && i + 1 < argc)
                a.opt[s] = argv[++i];
            else
                a.opt[s] = "1";
            continue;
        }
        a.pos.push_back(s);
    }
    if (a.has("--format")) a.opt["-f"] = a.opt["--format"];
    if (a.has("--output")) a.opt["-o"] = a.opt["--output"];
    if (a.has("--dry-run")) a.opt["-n"] = "1";
    return a;
}

AppSettings gSettings;

std::vector<Track> loadFiles(const std::vector<std::string>& args, bool recurse) {
    std::vector<std::string> paths;
    for (const auto& a : args) {
        if (isDirectory(a)) {
            auto l = listAudioFiles(a, recurse);
            paths.insert(paths.end(), l.begin(), l.end());
        } else if (fileExists(a)) {
            paths.push_back(a);
        } else {
            std::fprintf(stderr, "atagctl: %s: no such file or directory\n", a.c_str());
        }
    }
    auto tracks = readTracks(paths, nullptr);
    for (const auto& t : tracks)
        if (!t.readOk) std::fprintf(stderr, "atagctl: %s: %s\n", t.path.c_str(), t.error.c_str());
    return tracks;
}

std::vector<Track*> ptrs(std::vector<Track>& v) {
    std::vector<Track*> out;
    for (auto& t : v)
        if (t.readOk) out.push_back(&t);
    return out;
}

void printChanges(const Track& before, const Track& after) {
    std::printf("%s\n", after.path.c_str());
    for (const auto& f : after.fields.list()) {
        std::string old = before.fields.get(f.name), now = join(f.values, kMultiSep);
        if (old != now) std::printf("  %s: \"%s\" -> \"%s\"\n", f.name.c_str(), old.c_str(), now.c_str());
    }
    for (const auto& f : before.fields.list())
        if (!after.fields.has(f.name)) std::printf("  %s: removed\n", f.name.c_str());
    if (!(before.pictures == after.pictures))
        std::printf("  pictures: %zu -> %zu\n", before.pictures.size(), after.pictures.size());
}

// Writes tracks whose fields differ from what was read; prints a summary.
int commit(std::vector<Track*>& tracks, const std::vector<Track>& before, bool dry) {
    int changed = 0, failed = 0;
    for (size_t i = 0; i < tracks.size(); i++) {
        Track& t = *tracks[i];
        const Track& b = before[i];
        if (t.fields == b.fields && t.pictures == b.pictures) continue;
        printChanges(b, t);
        if (dry) {
            changed++;
            continue;
        }
        std::string err;
        if (writeTrack(t, gSettings.write, err))
            changed++;
        else {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            failed++;
        }
    }
    std::printf("%s tag in %d of %zu files.\n", dry ? "Would change" : "Saved", changed, tracks.size());
    return failed ? 1 : 0;
}

std::vector<Track> snapshot(const std::vector<Track*>& t) {
    std::vector<Track> s;
    for (auto* x : t) s.push_back(*x);
    return s;
}

int cmdShow(std::vector<Track*>& tracks) {
    for (auto* t : tracks) {
        std::printf("%s\n", t->path.c_str());
        const AudioInfo& in = t->info;
        std::printf("  [%s] %s, %d kbps, %d Hz, %s, %s%s\n", t->tagTypes.empty() ? "no tag" : t->tagTypes.c_str(),
                    in.codec.c_str(), in.bitrate, in.sampleRate, in.mode.c_str(), fmtDuration(in.length).c_str(),
                    in.vbr ? ", VBR" : "");
        for (const auto& f : t->fields.list())
            for (const auto& v : f.values) {
                std::string shown = replaceAll(v, "\n", "\\n");
                if (shown.size() > 200) shown = shown.substr(0, 200) + "...";
                std::printf("  %-22s %s\n", f.name.c_str(), shown.c_str());
            }
        for (const auto& p : t->pictures) {
            int w = 0, h = 0;
            imageSize(p.data, w, h);
            std::printf("  %-22s %s, %s, %dx%d, %s%s%s\n", "PICTURE", pictureTypeName(p.type).c_str(), p.mime.c_str(), w, h,
                        fmtSize((long long)p.data.size()).c_str(), p.description.empty() ? "" : ", ", p.description.c_str());
        }
    }
    return 0;
}

std::string findNamed(const std::string& nameOrPath, const std::string& dir, const std::string& ext) {
    if (fileExists(nameOrPath)) return nameOrPath;
    std::string p = joinPath(dir, nameOrPath);
    if (fileExists(p)) return p;
    if (fileExists(p + ext)) return p + ext;
    return "";
}

}  // namespace

int main(int argc, char** argv) {
    Args a = parseArgs(argc, argv);
    if (a.has("--version")) {
        std::printf("atagctl %s\n", AT_VERSION);
        return 0;
    }
    if (a.cmd.empty() || a.has("-h") || a.has("--help") || a.cmd == "help") {
        std::fputs(kUsage, stdout);
        return a.cmd.empty() && !a.has("-h") && !a.has("--help") ? 1 : 0;
    }
    loadSettings(gSettings);
    if (a.has("--id3v2.4")) gSettings.write.id3v2Version = 4;
    if (a.has("--id3v1")) {
        std::string m = a.get("--id3v1");
        gSettings.write.id3v1 = m == "write" ? Id3v1Mode::Write : m == "remove" ? Id3v1Mode::Remove : Id3v1Mode::Keep;
    }
    if (a.has("--keep-time")) gSettings.write.keepFileTime = true;
    if (a.has("--windows-safe")) gSettings.rename.windowsSafe = true;
    bool dry = a.has("-n");
    bool recurse = !a.has("--no-recurse");
    const std::string& cmd = a.cmd;

    if (cmd == "functions") {
        std::printf("Functions:\n");
        for (const auto& f : scriptFunctions()) std::printf("  %-36s %s\n", f.syntax, f.description);
        std::printf("\nInformation fields:\n");
        for (const auto& f : infoFields()) std::printf("  %-36s %s\n", f.syntax, f.description);
        return 0;
    }
    if (cmd == "actions") {
        for (const auto& g : loadActionGroups(actionsDir())) {
            std::printf("%s\n", g.name.c_str());
            for (const auto& x : g.actions) std::printf("    %s\n", actionDescription(x).c_str());
        }
        return 0;
    }
    if (cmd == "templates") {
        for (const auto& t : listExportTemplates(exportDir())) std::printf("%-20s .%s (%s)\n", t.name.c_str(), t.extension.c_str(), t.encoding.c_str());
        return 0;
    }
    if (cmd == "demo") {
        if (a.pos.empty()) {
            std::fprintf(stderr, "atagctl demo DIR\n");
            return 1;
        }
        std::string err;
        if (!makeDemoLibrary(a.pos[0], err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        std::printf("Demo files written to %s\n", a.pos[0].c_str());
        return 0;
    }
    if (cmd == "search") {
        TagSource src = asciiLower(a.get("--source", "musicbrainz"))[0] == 'd' ? TagSource::Discogs : TagSource::MusicBrainz;
        TsConfig cfg{gSettings.discogsToken, gSettings.mbCoverSize};
        std::vector<TsRelease> res;
        std::string err;
        std::string album = a.get("--album");
        if (album.empty() && !a.pos.empty()) album = join(a.pos, " ");
        if (!tsSearch(src, cfg, a.get("--artist"), album, res, err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        for (const auto& r : res)
            std::printf("%-36s  %s - %s (%s) [%s, %s, %d tracks, %s %s]\n", r.id.c_str(), r.artist.c_str(), r.title.c_str(),
                        r.year().c_str(), r.format.c_str(), r.country.c_str(), r.trackCount, r.label.c_str(), r.catalog.c_str());
        if (res.empty()) std::printf("Sorry, no entries are matching your search criteria.\n");
        return 0;
    }

    // Commands working on files.
    std::vector<std::string> fileArgs = a.pos;
    std::string first;
    if (cmd == "tag-tag" || cmd == "textfile" || cmd == "action" || cmd == "export" || cmd == "apply" || cmd == "filter" ||
        cmd == "cover") {
        if (fileArgs.empty()) {
            std::fprintf(stderr, "atagctl %s: missing argument (see --help)\n", cmd.c_str());
            return 1;
        }
        first = fileArgs[0];
        fileArgs.erase(fileArgs.begin());
    }
    std::vector<std::string> assignments;
    if (cmd == "set") {
        std::vector<std::string> rest;
        for (const auto& p : fileArgs) {
            size_t eq = p.find('=');
            if (eq != std::string::npos && eq > 0 && !fileExists(p)) assignments.push_back(p);
            else rest.push_back(p);
        }
        fileArgs = rest;
    }
    std::string coverImage;
    if (cmd == "cover" && first == "add") {
        if (fileArgs.empty()) {
            std::fprintf(stderr, "atagctl cover add IMAGE FILE...\n");
            return 1;
        }
        coverImage = fileArgs[0];
        fileArgs.erase(fileArgs.begin());
    }
    if (fileArgs.empty()) {
        std::fprintf(stderr, "atagctl %s: no files given\n", cmd.c_str());
        return 1;
    }
    std::vector<Track> store = loadFiles(fileArgs, recurse);
    std::vector<Track*> tracks = ptrs(store);
    std::vector<Track> before = snapshot(tracks);
    std::string fmt = a.get("-f");

    if (cmd == "show") return cmdShow(tracks);
    if (cmd == "get") {
        int i = 0;
        for (auto* t : tracks) {
            ScriptEnv env;
            env.track = t;
            env.counter = ++i;
            env.total = int(tracks.size());
            std::printf("%s\n", evalScript(fmt.empty() ? "%artist% - %title%" : fmt, env).c_str());
        }
        return 0;
    }
    if (cmd == "filter") {
        Filter f(first);
        if (!f.valid()) {
            std::fprintf(stderr, "atagctl: filter: %s\n", f.error().c_str());
            return 1;
        }
        for (auto* t : tracks)
            if (f.matches(*t)) std::printf("%s\n", t->path.c_str());
        return 0;
    }
    if (cmd == "set") {
        if (assignments.empty()) {
            std::fprintf(stderr, "atagctl set FIELD=VALUE... FILE...\n");
            return 1;
        }
        for (auto* t : tracks)
            for (const auto& s : assignments) {
                size_t eq = s.find('=');
                t->fields.set(s.substr(0, eq), s.substr(eq + 1));
            }
        return commit(tracks, before, dry);
    }
    if (cmd == "remove-tag") {
        std::vector<std::string> types;
        if (a.has("--types"))
            for (const auto& x : split(a.get("--types"), ",")) types.push_back(trim(x));
        int n = 0;
        for (auto* t : tracks) {
            std::printf("%s\n", t->path.c_str());
            if (dry) continue;
            std::string err;
            if (removeTags(*t, types, err)) n++;
            else std::fprintf(stderr, "atagctl: %s\n", err.c_str());
        }
        std::printf("Tag removed from %d of %zu files.\n", n, tracks.size());
        return 0;
    }
    if (cmd == "tag-tag") {
        if (fmt.empty()) {
            std::fprintf(stderr, "atagctl tag-tag FIELD -f FORMAT FILE...\n");
            return 1;
        }
        int i = 0;
        for (auto* t : tracks) formatField(*t, asciiUpper(first), fmt, ++i, int(tracks.size()));
        return commit(tracks, before, dry);
    }
    if (cmd == "from-filename") {
        GuessPattern g = compileGuess(fmt);
        if (!g.ok) {
            std::fprintf(stderr, "atagctl: %s\n", g.error.c_str());
            return 1;
        }
        for (auto* t : tracks) {
            std::vector<std::pair<std::string, std::string>> vals;
            if (!guessValues(g, guessSource(t->path, g.separators), vals)) {
                std::fprintf(stderr, "atagctl: %s: does not match the pattern\n", t->path.c_str());
                continue;
            }
            for (const auto& [f, v] : vals) t->fields.set(f, v);
        }
        return commit(tracks, before, dry);
    }
    if (cmd == "textfile") {
        std::string text;
        if (!readFile(first, text)) {
            std::fprintf(stderr, "atagctl: cannot read %s\n", first.c_str());
            return 1;
        }
        std::string err;
        textToTags(tracks, split(replaceAll(text, "\r\n", "\n"), "\n"), fmt, err);
        if (!err.empty()) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        return commit(tracks, before, dry);
    }
    if (cmd == "number") {
        NumberingOptions no;
        no.startTrack = int(leadingInt(a.get("--start", "1"), 1));
        no.leadingZeros = a.has("--zeros");
        no.saveTotal = a.has("--total");
        no.resetPerDirectory = !a.has("--continuous");
        no.setDisc = a.has("--disc");
        autoNumber(tracks, no);
        return commit(tracks, before, dry);
    }
    if (cmd == "cover") {
        if (first == "add") {
            Picture p;
            std::string err;
            if (!loadPictureFile(coverImage, p, err)) {
                std::fprintf(stderr, "atagctl: %s\n", err.c_str());
                return 1;
            }
            p.type = int(leadingInt(a.get("--type", "3"), 3));
            for (auto* t : tracks) {
                if (a.has("--replace")) t->pictures.clear();
                t->pictures.erase(std::remove_if(t->pictures.begin(), t->pictures.end(), [&](const Picture& x) { return x.type == p.type; }),
                                  t->pictures.end());
                t->pictures.insert(t->pictures.begin(), p);
            }
            return commit(tracks, before, dry);
        }
        if (first == "remove") {
            for (auto* t : tracks) t->pictures.clear();
            return commit(tracks, before, dry);
        }
        if (first == "extract") {
            std::string name = a.get("-o", gSettings.coverFilename);
            for (auto* t : tracks) {
                if (t->pictures.empty()) continue;
                ScriptEnv env;
                env.track = t;
                std::string n = evalScript(name, env);
                std::string base = n[0] == '/' ? n : joinPath(dirName(t->path), n);
                std::string written, err;
                if (dry) {
                    std::printf("%s.%s\n", base.c_str(), pictureExtension(t->pictures[0]).c_str());
                    continue;
                }
                if (savePictureFile(t->pictures[0], base, written, err)) std::printf("%s\n", written.c_str());
                else std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            }
            return 0;
        }
        std::fprintf(stderr, "atagctl cover add|extract|remove ...\n");
        return 1;
    }
    if (cmd == "action") {
        std::string path = findNamed(first, actionsDir(), ".mta");
        ActionGroup g;
        if (path.empty() || !loadActionGroup(path, g)) {
            std::fprintf(stderr, "atagctl: action group \"%s\" not found\n", first.c_str());
            return 1;
        }
        if (dry) {
            int i = 0;
            for (auto* t : tracks) {
                Track copy = *t;
                ActionContext ctx;
                ctx.counter = ++i;
                ctx.total = int(tracks.size());
                ctx.rename = gSettings.rename;
                for (const auto& x : g.actions) applyAction(x, copy, ctx);
                if (!ctx.newPath.empty()) copy.path = ctx.newPath;
                printChanges(*t, copy);
                if (!ctx.newPath.empty()) std::printf("  renamed from %s\n", t->path.c_str());
                for (const auto& w : ctx.warnings) std::printf("  warning: %s\n", w.c_str());
            }
            return 0;
        }
        auto res = runActions(g.actions, tracks, gSettings.write, gSettings.rename);
        for (const auto& e : res.errors) std::fprintf(stderr, "atagctl: %s\n", e.c_str());
        std::printf("Changed %d, renamed %d of %zu files.\n", res.changed, res.renamed, tracks.size());
        return 0;
    }
    if (cmd == "rename" || cmd == "rename-ff") {
        if (cmd == "rename" && fmt.empty()) {
            std::fprintf(stderr, "atagctl rename -f FORMAT FILE...\n");
            return 1;
        }
        int i = 0, n = 0;
        for (auto* t : tracks) {
            std::string to;
            if (cmd == "rename") {
                to = formatFilename(*t, fmt, gSettings.rename, ++i, int(tracks.size()));
            } else {
                std::string nn;
                if (!filenameToFilename(stem(t->path), a.get("--old"), a.get("--new"), nn)) continue;
                std::string ext = extension(t->path);
                to = joinPath(dirName(t->path), sanitizeFilenamePart(nn, gSettings.rename.windowsSafe) + (ext.empty() ? "" : "." + ext));
            }
            if (to.empty() || to == t->path) continue;
            std::printf("%s\n  -> %s\n", t->path.c_str(), to.c_str());
            if (dry) {
                n++;
                continue;
            }
            std::string err;
            if (renameFile(t->path, to, err)) n++;
            else std::fprintf(stderr, "atagctl: %s\n", err.c_str());
        }
        std::printf("%s %d of %zu files.\n", dry ? "Would rename" : "Renamed", n, tracks.size());
        return 0;
    }
    if (cmd == "export") {
        std::string path = findNamed(first, exportDir(), ".mte");
        ExportTemplate t;
        std::string err;
        if (path.empty() || !loadExportTemplate(path, t, err)) {
            std::fprintf(stderr, "atagctl: export template \"%s\" not found\n", first.c_str());
            return 1;
        }
        std::vector<const Track*> ct(tracks.begin(), tracks.end());
        std::string out = a.get("-o");
        if (out.empty() || out == "-") {
            std::fputs(renderExport(t, ct, "").c_str(), stdout);
            return 0;
        }
        if (dry) {
            std::printf("Would export %zu files to '%s'.\n", ct.size(), out.c_str());
            return 0;
        }
        if (!exportToFile(t, ct, out, a.has("--append"), a.has("--bom"), err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        std::printf("Export processed %zu files and wrote to file '%s'.\n", ct.size(), out.c_str());
        return 0;
    }
    if (cmd == "replaygain") {
        if (findRsgain().empty()) {
            std::fprintf(stderr, "atagctl: rsgain is not installed (https://github.com/complexlogic/rsgain)\n");
            return 1;
        }
        ReplayGainOptions ro = gSettings.replayGain;
        if (a.has("--group")) {
            std::string g = a.get("--group");
            using G = ReplayGainOptions::Group;
            if (g == "folder") ro.group = G::Folder;
            else if (g == "tag") ro.group = G::AlbumTag;
            else if (g == "all") ro.group = G::All;
            else if (g == "none") ro.group = G::None;
            else {
                std::fprintf(stderr, "atagctl: --group is folder, tag, all or none\n");
                return 1;
            }
        }
        if (a.has("--target")) ro.target = std::atof(a.get("--target").c_str());
        if (a.has("--clip")) ro.clip = a.get("--clip").empty() ? '?' : a.get("--clip")[0];
        if (a.has("--max-peak")) ro.maxPeak = std::atof(a.get("--max-peak").c_str());
        if (a.has("--opus-mode")) ro.opusMode = a.get("--opus-mode").empty() ? '?' : a.get("--opus-mode")[0];
        if (a.has("--true-peak")) ro.truePeak = true;
        if (a.has("--skip-existing")) ro.skipExisting = true;
        if (a.has("--lowercase")) ro.lowercase = true;
        ro.keepFileTime = gSettings.write.keepFileTime;
        if (a.has("--id3v2.4")) ro.id3v2Version = 4;
        std::string err;
        if (!checkReplayGainOptions(ro, err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        bool remove = a.has("--remove");
        if (remove && dry) {
            size_t n = 0;
            for (const Track* t : tracks)
                if (!replayGainSummary(t->fields).empty()) {
                    std::printf("%s\n  would remove: %s\n", t->path.c_str(), replayGainSummary(t->fields).c_str());
                    n++;
                }
            std::printf("%zu of %zu files have ReplayGain tags.\n", n, tracks.size());
            return 0;
        }
        std::vector<const Track*> ct(tracks.begin(), tracks.end());
        auto groups = replayGainGroups(ct, remove ? ReplayGainOptions::Group::None : ro.group);
        ReplayGainMode mode = remove ? ReplayGainMode::Remove : dry ? ReplayGainMode::Scan : ReplayGainMode::Write;
        ReplayGainReport rep;
        bool tty = isatty(fileno(stderr));
        runReplayGain(groups, ro, mode, rep, [&](size_t done, size_t total, const std::string& name) {
            if (tty && total) std::fprintf(stderr, "\r\033[K%zu/%zu %s", done, total, name.c_str());
        });
        if (tty) std::fprintf(stderr, "\r\033[K");
        for (const auto& r : rep.rows) {
            if (remove) continue;
            std::printf("%s%s\n  %s LUFS, gain %s dB, peak %s%s\n", r.album ? "Album: " : "", r.path.c_str(), r.loudness.c_str(),
                        r.gain.c_str(), r.peak.c_str(), r.clipAdjusted ? " (lowered against clipping)" : "");
        }
        for (const auto& e : rep.errors) std::fprintf(stderr, "atagctl: %s\n", e.c_str());
        size_t ok = 0;
        for (const auto& r : rep.rows)
            if (!r.album) ok++;
        if (remove)
            std::printf("ReplayGain tags removed from %zu files.\n", rep.errors.empty() ? rep.files : ok);
        else
            std::printf("%zu files %s%s.\n", ok, dry ? "measured" : "measured and tagged",
                        ro.group == ReplayGainOptions::Group::None ? "" : ", album gain per group");
        return rep.errors.empty() ? 0 : 1;
    }
    if (cmd == "playlist") {
        std::string out = a.get("-o");
        if (out.empty()) {
            std::fprintf(stderr, "atagctl playlist -o FILE.m3u8 FILE...\n");
            return 1;
        }
        PlaylistOptions po;
        po.extended = gSettings.playlistExtended;
        po.relative = gSettings.playlistRelative;
        std::vector<const Track*> ct(tracks.begin(), tracks.end());
        std::string err;
        if (dry) {
            std::printf("Would create playlist \"%s\" from %zu files.\n", out.c_str(), ct.size());
            return 0;
        }
        if (!writePlaylist(out, ct, po, err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        std::printf("Playlist \"%s\" created from %zu files.\n", out.c_str(), ct.size());
        return 0;
    }
    if (cmd == "apply") {
        TagSource src = asciiLower(a.get("--source", "musicbrainz"))[0] == 'd' ? TagSource::Discogs : TagSource::MusicBrainz;
        TsConfig cfg{gSettings.discogsToken, gSettings.mbCoverSize};
        std::vector<TsRelease> res;
        std::string err;
        if (!tsSearch(src, cfg, "", first, res, err) || res.empty()) {
            std::fprintf(stderr, "atagctl: %s\n", err.empty() ? "release not found" : err.c_str());
            return 1;
        }
        TsRelease r = res[0];
        if (r.tracks.empty() && !tsRelease(src, cfg, r.id, r, err)) {
            std::fprintf(stderr, "atagctl: %s\n", err.c_str());
            return 1;
        }
        std::vector<const Track*> ct(tracks.begin(), tracks.end());
        auto map = matchTracks(r, ct);
        TsApply opt;
        opt.leadingZeros = a.has("--zeros");
        Picture cover;
        bool haveCover = a.has("--cover") && tsCover(r, cfg, cover, err);
        if (a.has("--cover") && !haveCover) std::fprintf(stderr, "atagctl: cover: %s\n", err.c_str());
        for (size_t i = 0; i < tracks.size(); i++) {
            if (map[i] < 0) continue;
            applyRelease(r, size_t(map[i]), *tracks[i], opt);
            if (haveCover) {
                tracks[i]->pictures.erase(std::remove_if(tracks[i]->pictures.begin(), tracks[i]->pictures.end(),
                                                         [](const Picture& p) { return p.type == 3; }),
                                          tracks[i]->pictures.end());
                tracks[i]->pictures.insert(tracks[i]->pictures.begin(), cover);
            }
        }
        return commit(tracks, before, dry);
    }
    std::fprintf(stderr, "atagctl: unknown command \"%s\" (see --help)\n", cmd.c_str());
    return 1;
}
