#include "actions.hpp"

#include <glib.h>

#include <algorithm>
#include <filesystem>

#include "cover.hpp"
#include "script.hpp"
#include "textutil.hpp"

namespace at {

const std::vector<ActionTypeInfo>& actionTypes() {
    static const std::vector<ActionTypeInfo> t = {
        {ActionType::CaseConversion, "Case conversion"},
        {ActionType::ExportCover, "Export cover to file"},
        {ActionType::FormatValue, "Format value"},
        {ActionType::GuessValues, "Guess values"},
        {ActionType::ImportCover, "Import cover from file"},
        {ActionType::ImportText, "Import text file"},
        {ActionType::ExportText, "Export field to text file"},
        {ActionType::MergeFields, "Merge duplicate fields"},
        {ActionType::RemoveDuplicates, "Remove duplicate fields"},
        {ActionType::RemoveFields, "Remove fields"},
        {ActionType::RemoveFieldsExcept, "Remove fields except"},
        {ActionType::Replace, "Replace"},
        {ActionType::ReplaceRegex, "Replace with regular expression"},
        {ActionType::SetCoverProperties, "Set cover properties"},
        {ActionType::AdjustCover, "Adjust cover"},
        {ActionType::SplitField, "Split field by separator"},
    };
    return t;
}

std::string actionTypeName(ActionType t) {
    for (const auto& i : actionTypes())
        if (i.type == t) return i.name;
    return "Unknown action";
}

namespace {

const char* caseName(int m) {
    switch (CaseMode(m)) {
    case CaseMode::Lower: return "lower case";
    case CaseMode::Upper: return "UPPER CASE";
    case CaseMode::Mixed: return "Mixed Case";
    case CaseMode::Sentence: return "Sentence";
    case CaseMode::FirstUpper: return "First letter upper";
    }
    return "?";
}

std::string q(const std::string& s) { return "'" + s + "'"; }

}  // namespace

std::string actionDescription(const Action& a) {
    std::string f = a.field == "_ALL" ? "all fields" : a.field;
    switch (a.type) {
    case ActionType::Replace: return "Replace " + q(a.p1) + " -> " + q(a.p2) + " in " + f;
    case ActionType::ReplaceRegex: return "Regular expression " + q(a.p1) + " -> " + q(a.p2) + " in " + f;
    case ActionType::CaseConversion: return std::string("Case conversion ") + caseName(a.mode) + " of " + f;
    case ActionType::FormatValue: return "Format value " + a.field + ": " + a.p1;
    case ActionType::GuessValues: return "Guess values from " + a.p1 + ": " + a.p2;
    case ActionType::RemoveFields: return "Remove fields " + a.field;
    case ActionType::RemoveFieldsExcept: return "Remove fields except " + a.field;
    case ActionType::SplitField: return "Split " + a.field + " by " + q(a.p1);
    case ActionType::MergeFields: return "Merge duplicate " + a.field + " with " + q(a.p1);
    case ActionType::RemoveDuplicates: return "Remove duplicate values of " + f;
    case ActionType::ImportCover: return "Import cover from " + a.p1 + " as " + pictureTypeName(a.mode);
    case ActionType::ExportCover: return "Export cover to " + a.p1;
    case ActionType::ImportText: return "Import " + a.p1 + " into " + a.field;
    case ActionType::ExportText: return "Export " + a.field + " to " + a.p1;
    case ActionType::SetCoverProperties: return "Set covers to " + pictureTypeName(a.mode) + (a.p1.empty() ? "" : ", " + q(a.p1));
    case ActionType::AdjustCover: return "Adjust cover to max. " + a.p1 + " px";
    }
    return actionTypeName(a.type);
}

namespace {

// The text fields an action works on.
std::vector<std::string> targetFields(const Track& t, const std::string& field) {
    std::vector<std::string> out;
    if (field == "_ALL" || field.empty()) {
        for (const auto& f : t.fields.list()) out.push_back(f.name);
    } else {
        for (const auto& f : split(field, ";")) {
            std::string n = asciiUpper(trim(f));
            if (!n.empty()) out.push_back(n);
        }
    }
    return out;
}

bool fieldPatternMatch(const std::string& pattern, const std::string& name) {
    std::string p = asciiUpper(trim(pattern));
    if (p.find_first_of("*?") != std::string::npos) return g_pattern_match_simple(p.c_str(), name.c_str());
    return p == name;
}

bool isPictureName(const std::string& n) {
    std::string u = asciiUpper(trim(n));
    return u == "PICTURE" || u == "COVER" || u == "COVERART" || u == "APIC" || u == "METADATA_BLOCK_PICTURE";
}

std::string literalRegexReplace(const std::string& s, const std::string& pattern, const std::string& to, bool caseless) {
    GError* err = nullptr;
    int flags = caseless ? G_REGEX_CASELESS : 0;
    GRegex* re = g_regex_new(pattern.c_str(), GRegexCompileFlags(flags), G_REGEX_MATCH_DEFAULT, &err);
    if (!re) {
        if (err) g_error_free(err);
        return s;
    }
    gchar* r = g_regex_replace_literal(re, s.c_str(), gssize(s.size()), 0, to.c_str(), G_REGEX_MATCH_DEFAULT, nullptr);
    std::string out = r ? r : s;
    g_free(r);
    g_regex_unref(re);
    return out;
}

std::string replaceText(const std::string& s, const std::string& from, const std::string& to, bool cs, bool words) {
    if (from.empty()) return s;
    if (cs && !words) return replaceAll(s, from, to);
    gchar* esc = g_regex_escape_string(from.c_str(), -1);
    std::string pattern = esc;
    g_free(esc);
    // Whole words only: the match must not touch letters or digits on either side.
    if (words) pattern = "(?<![\\p{L}\\p{N}])" + pattern + "(?![\\p{L}\\p{N}])";
    return literalRegexReplace(s, pattern, to, !cs);
}

template <class F>
bool mapValues(Track& t, const std::string& field, F fn) {
    bool changed = false;
    for (const auto& name : targetFields(t, field)) {
        const auto* v = t.fields.values(name);
        if (!v) continue;
        std::vector<std::string> nv;
        for (const auto& x : *v) nv.push_back(fn(x));
        if (nv != *v) {
            t.fields.setValues(name, nv);
            changed = true;
        }
    }
    return changed;
}

ScriptEnv envFor(const Track& t, const ActionContext& ctx) {
    ScriptEnv env;
    env.track = &t;
    env.counter = ctx.counter;
    env.total = ctx.total;
    return env;
}

}  // namespace

bool applyAction(const Action& a, Track& t, ActionContext& ctx) {
    switch (a.type) {
    case ActionType::Replace:
        if (a.field == "_FILENAME") {
            std::string base = ctx.newPath.empty() ? t.path : ctx.newPath;
            std::string n = replaceText(stem(base), a.p1, a.p2, a.caseSensitive, a.wholeWord);
            if (n == stem(base) || trim(n).empty()) return false;
            std::string ext = extension(base);
            ctx.newPath = joinPath(dirName(base), sanitizeFilenamePart(n, ctx.rename.windowsSafe, ctx.rename.invalidReplacement) +
                                                     (ext.empty() ? "" : "." + ext));
            return true;
        }
        return mapValues(t, a.field, [&](const std::string& v) { return replaceText(v, a.p1, a.p2, a.caseSensitive, a.wholeWord); });
    case ActionType::ReplaceRegex: {
        bool ok = true;
        if (a.field == "_FILENAME") {
            std::string base = ctx.newPath.empty() ? t.path : ctx.newPath;
            std::string n = regexReplace(stem(base), a.p1, a.p2, !a.caseSensitive, &ok);
            if (!ok) ctx.warnings.push_back("Invalid regular expression: " + a.p1);
            if (n == stem(base) || trim(n).empty()) return false;
            std::string ext = extension(base);
            ctx.newPath = joinPath(dirName(base), sanitizeFilenamePart(n, ctx.rename.windowsSafe, ctx.rename.invalidReplacement) +
                                                     (ext.empty() ? "" : "." + ext));
            return true;
        }
        bool changed = mapValues(t, a.field, [&](const std::string& v) { return regexReplace(v, a.p1, a.p2, !a.caseSensitive, &ok); });
        if (!ok) ctx.warnings.push_back("Invalid regular expression: " + a.p1);
        return changed;
    }
    case ActionType::CaseConversion:
        return mapValues(t, a.field, [&](const std::string& v) {
            switch (CaseMode(a.mode)) {
            case CaseMode::Lower: return toLower(v);
            case CaseMode::Upper: return toUpper(v);
            case CaseMode::Mixed: return capsMixed(v, a.chars);
            case CaseMode::Sentence: return capsSentence(v);
            case CaseMode::FirstUpper: return capsFirst(v, a.chars);
            }
            return v;
        });
    case ActionType::FormatValue: {
        std::string f = asciiUpper(trim(a.field));
        if (f == "_FILENAME" || f == "_PATH" || f == "_DIRECTORY") {
            Track tmp = t;
            if (!ctx.newPath.empty()) tmp.path = ctx.newPath;
            std::string target;
            if (f == "_FILENAME" || f == "_PATH") {
                target = formatFilename(tmp, a.p1, ctx.rename, ctx.counter, ctx.total);
            } else {
                // New directory name for the file's directory (the file name stays).
                ScriptEnv env = envFor(tmp, ctx);
                env.filenameMode = true;
                env.folderSepReplacement = ctx.rename.folderSepReplacement;
                std::string d = replaceAll(evalScript(a.p1, env), "\\", "/");
                if (trim(d).empty()) return false;
                std::vector<std::string> comps;
                for (auto c : split(d, "/")) {
                    c = trim(sanitizeFilenamePart(c, ctx.rename.windowsSafe, ctx.rename.invalidReplacement));
                    if (!c.empty() && c != "." && c != "..") comps.push_back(c);
                }
                if (comps.empty()) return false;
                std::string rel = join(comps, "/");
                std::string base = (d[0] == '/') ? "/" + rel : joinPath(dirName(dirName(tmp.path)), rel);
                target = joinPath(base, baseName(tmp.path));
            }
            if (target.empty() || target == tmp.path) return false;
            ctx.newPath = target;
            return true;
        }
        ScriptEnv env = envFor(t, ctx);
        std::string v = evalScript(a.p1, env);
        std::string old = t.fields.get(f);
        if (v == old) return false;
        t.fields.set(f, v);
        return true;
    }
    case ActionType::GuessValues: {
        ScriptEnv env = envFor(t, ctx);
        std::string src = evalScript(a.p1, env);
        GuessPattern g = compileGuess(a.p2);
        std::vector<std::pair<std::string, std::string>> vals;
        if (!guessValues(g, src, vals)) return false;
        bool changed = false;
        for (const auto& [f, v] : vals) {
            if (t.fields.get(f) != v) {
                t.fields.set(f, v);
                changed = true;
            }
        }
        return changed;
    }
    case ActionType::RemoveFields: {
        bool changed = false;
        for (const auto& pat : split(a.field, ";")) {
            if (trim(pat).empty()) continue;
            if (isPictureName(pat) && !t.pictures.empty()) {
                t.pictures.clear();
                changed = true;
                continue;
            }
            std::vector<std::string> rm;
            for (const auto& f : t.fields.list())
                if (fieldPatternMatch(pat, f.name)) rm.push_back(f.name);
            for (const auto& n : rm) t.fields.remove(n);
            changed |= !rm.empty();
        }
        return changed;
    }
    case ActionType::RemoveFieldsExcept: {
        auto keep = split(a.field, ";");
        auto kept = [&](const std::string& n) {
            for (const auto& k : keep)
                if (!trim(k).empty() && fieldPatternMatch(k, n)) return true;
            return false;
        };
        std::vector<std::string> rm;
        for (const auto& f : t.fields.list())
            if (!kept(f.name)) rm.push_back(f.name);
        for (const auto& n : rm) t.fields.remove(n);
        bool keepPics = false;
        for (const auto& k : keep) keepPics |= isPictureName(k);
        bool changed = !rm.empty();
        if (!keepPics && !t.pictures.empty()) {
            t.pictures.clear();
            changed = true;
        }
        return changed;
    }
    case ActionType::SplitField: {
        if (a.p1.empty()) return false;
        bool changed = false;
        for (const auto& name : targetFields(t, a.field)) {
            const auto* v = t.fields.values(name);
            if (!v) continue;
            std::vector<std::string> nv;
            for (const auto& x : *v)
                for (const auto& part : split(x, a.p1))
                    if (!trim(part).empty()) nv.push_back(trim(part));
            if (nv != *v) {
                t.fields.setValues(name, nv);
                changed = true;
            }
        }
        return changed;
    }
    case ActionType::MergeFields: {
        bool changed = false;
        for (const auto& name : targetFields(t, a.field)) {
            const auto* v = t.fields.values(name);
            if (!v || v->size() < 2) continue;
            t.fields.setValues(name, {join(*v, a.p1)});
            changed = true;
        }
        return changed;
    }
    case ActionType::RemoveDuplicates: {
        bool changed = false;
        for (const auto& name : targetFields(t, a.field)) {
            const auto* v = t.fields.values(name);
            if (!v) continue;
            std::vector<std::string> nv;
            for (const auto& x : *v)
                if (std::find(nv.begin(), nv.end(), x) == nv.end()) nv.push_back(x);
            if (nv.size() != v->size()) {
                t.fields.setValues(name, nv);
                changed = true;
            }
        }
        return changed;
    }
    case ActionType::ImportCover: {
        ScriptEnv env = envFor(t, ctx);
        std::string name = evalScript(a.p1.empty() ? "folder.jpg" : a.p1, env);
        std::string file = name.size() && name[0] == '/' ? findImage(dirName(name), baseName(name)) : findImage(dirName(t.path), name);
        if (file.empty()) {
            ctx.warnings.push_back("No image \"" + name + "\" for " + baseName(t.path));
            return false;
        }
        Picture p;
        std::string err;
        if (!loadPictureFile(file, p, err)) {
            ctx.warnings.push_back(err);
            return false;
        }
        p.type = a.mode;
        if (a.flag) t.pictures.clear();
        // Replace a picture of the same type instead of adding a duplicate.
        auto it = std::find_if(t.pictures.begin(), t.pictures.end(), [&](const Picture& x) { return x.type == p.type; });
        if (it != t.pictures.end()) {
            if (*it == p) return a.flag;
            *it = p;
        } else {
            t.pictures.insert(t.pictures.begin(), p);
        }
        return true;
    }
    case ActionType::ExportCover: {
        if (t.pictures.empty()) return false;
        ScriptEnv env = envFor(t, ctx);
        std::string name = evalScript(a.p1.empty() ? "folder" : a.p1, env);
        if (trim(name).empty()) return false;
        const Picture* pic = &t.pictures[0];
        for (const auto& p : t.pictures)
            if (p.type == 3) {
                pic = &p;
                break;
            }
        std::string base = name[0] == '/' ? name : joinPath(dirName(t.path), name);
        std::string written, err;
        if (!savePictureFile(*pic, base, written, err)) ctx.warnings.push_back(err);
        return false;  // the tag is unchanged
    }
    case ActionType::ImportText: {
        ScriptEnv env = envFor(t, ctx);
        std::string name = evalScript(a.p1, env);
        std::string path = name.size() && name[0] == '/' ? name : joinPath(dirName(t.path), name);
        std::string text;
        if (!readFile(path, text)) {
            ctx.warnings.push_back("Cannot read \"" + path + "\"");
            return false;
        }
        if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
        text = fixUtf8(replaceAll(text, "\r\n", "\n"));
        std::string f = asciiUpper(a.field);
        if (t.fields.first(f) == text) return false;
        t.fields.setValues(f, {text});
        return true;
    }
    case ActionType::ExportText: {
        std::string v = t.fields.first(asciiUpper(a.field));
        if (v.empty()) return false;
        ScriptEnv env = envFor(t, ctx);
        std::string name = evalScript(a.p1, env);
        std::string path = name.size() && name[0] == '/' ? name : joinPath(dirName(t.path), name);
        if (!writeFile(path, v)) ctx.warnings.push_back("Cannot write \"" + path + "\"");
        return false;
    }
    case ActionType::SetCoverProperties: {
        bool changed = false;
        for (auto& p : t.pictures) {
            if (p.type != a.mode || (!a.flag && p.description != a.p1)) {
                p.type = a.mode;
                if (!a.flag) p.description = a.p1;
                changed = true;
            }
        }
        return changed;
    }
    case ActionType::AdjustCover: {
        int maxSize = int(leadingInt(a.p1, 500));
        bool changed = false;
        for (auto& p : t.pictures) {
            int w = 0, h = 0;
            imageSize(p.data, w, h);
            CoverScale sc = CoverScale(std::clamp(int(leadingInt(a.p2, 0)), 0, 2));
            bool needs = (w > maxSize || h > maxSize) || (sc != CoverScale::Proportional && w != h);
            if (!needs) continue;
            std::string err;
            int quality = a.mode > 0 ? a.mode : 90;
            if (adjustPicture(p, maxSize, sc, a.chars == "png" ? "png" : a.chars == "jpeg" ? "jpeg" : "", quality, err))
                changed = true;
            else
                ctx.warnings.push_back(err);
        }
        return changed;
    }
    }
    return false;
}

ActionRunResult runActions(const std::vector<Action>& actions, std::vector<Track*>& tracks, const WriteOptions& wopt,
                           const RenameOptions& ropt, const std::function<void(size_t, size_t)>& progress) {
    ActionRunResult res;
    for (size_t i = 0; i < tracks.size(); i++) {
        Track& t = *tracks[i];
        ActionContext ctx;
        ctx.counter = int(i + 1);
        ctx.total = int(tracks.size());
        ctx.rename = ropt;
        Fields beforeF = t.fields;
        auto beforeP = t.pictures;
        for (const auto& a : actions) applyAction(a, t, ctx);
        for (const auto& w : ctx.warnings) res.errors.push_back(w);
        bool tagChanged = t.fields != beforeF || !(t.pictures == beforeP);
        if (tagChanged) {
            std::string err;
            if (writeTrack(t, wopt, err))
                res.changed++;
            else {
                res.errors.push_back(err);
                t.fields = beforeF;
                t.pictures = beforeP;
            }
        }
        if (!ctx.newPath.empty() && ctx.newPath != t.path) {
            std::string err;
            if (renameFile(t.path, ctx.newPath, err)) {
                t.path = ctx.newPath;
                res.renamed++;
            } else {
                res.errors.push_back(err);
            }
        }
        if (progress) progress(i + 1, tracks.size());
    }
    return res;
}

// ---------------------------------------------------------------------------------------------
// .mta files: [#n] sections; values are kept verbatim (a replacement may be a single space).

bool loadActionGroup(const std::string& path, ActionGroup& g) {
    std::string text;
    if (!readFile(path, text)) return false;
    if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
    else if (!validUtf8(text)) {
        gchar* u = g_convert(text.data(), gssize(text.size()), "UTF-8", "WINDOWS-1252", nullptr, nullptr, nullptr);
        if (u) {
            text = u;
            g_free(u);
        }
    }
    g.name = stem(path);
    g.actions.clear();
    std::map<int, std::map<std::string, std::string>> secs;
    int cur = -1;
    for (auto line : split(text, "\n")) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.size() > 2 && t[0] == '[' && t[1] == '#' && t.back() == ']') {
            cur = int(leadingInt(t.substr(2), -1));
            continue;
        }
        if (cur < 0) continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        secs[cur][trim(line.substr(0, eq))] = line.substr(eq + 1);
    }
    for (const auto& [n, kv] : secs) {
        auto get = [&](const char* k) {
            auto it = kv.find(k);
            return it == kv.end() ? std::string() : it->second;
        };
        Action a;
        a.type = ActionType(int(leadingInt(get("T"), 2)));
        a.field = get("F");
        a.p1 = get("1");
        a.p2 = get("2");
        int flags = int(leadingInt(get("3"), 0));
        a.caseSensitive = flags & 1;
        a.wholeWord = flags & 2;
        a.mode = int(leadingInt(get("4"), 0));
        if (kv.count("5")) a.chars = get("5");
        a.flag = leadingInt(get("6"), 0) != 0;
        if (a.type == ActionType::CaseConversion) a.mode = int(leadingInt(get("1"), 2)), a.p1.clear();
        bool known = false;
        for (const auto& i : actionTypes()) known |= i.type == a.type;
        if (!known) continue;
        g.actions.push_back(a);
    }
    return true;
}

bool saveActionGroup(const std::string& path, const ActionGroup& g) {
    std::string out;
    for (size_t i = 0; i < g.actions.size(); i++) {
        const auto& a = g.actions[i];
        out += "[#" + std::to_string(i) + "]\n";
        out += "T=" + std::to_string(int(a.type)) + "\n";
        out += "F=" + a.field + "\n";
        if (a.type == ActionType::CaseConversion) {
            out += "1=" + std::to_string(a.mode) + "\n";
        } else {
            out += "1=" + a.p1 + "\n";
            out += "2=" + a.p2 + "\n";
        }
        out += "3=" + std::to_string((a.caseSensitive ? 1 : 0) | (a.wholeWord ? 2 : 0)) + "\n";
        if (a.type != ActionType::CaseConversion) out += "4=" + std::to_string(a.mode) + "\n";
        out += "5=" + a.chars + "\n";
        out += "6=" + std::string(a.flag ? "1" : "0") + "\n\n";
    }
    return writeFile(path, out);
}

std::vector<ActionGroup> loadActionGroups(const std::string& dir) {
    namespace fs = std::filesystem;
    std::vector<ActionGroup> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (asciiLower(it->path().extension().string()) != ".mta") continue;
        ActionGroup g;
        if (loadActionGroup(it->path().string(), g)) out.push_back(std::move(g));
    }
    std::sort(out.begin(), out.end(), [](const ActionGroup& a, const ActionGroup& b) { return naturalCompare(a.name, b.name) < 0; });
    return out;
}

}  // namespace at
