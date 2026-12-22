#include "exporter.hpp"

#include <glib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

#include "script.hpp"
#include "textutil.hpp"

namespace at {

namespace {

// Finds the matching ')' for the '(' at position open, honouring 'quotes' and nesting.
size_t matchParen(const std::string& s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); i++) {
        char c = s[i];
        if (c == '\'') {
            size_t e = s.find('\'', i + 1);
            if (e == std::string::npos) return std::string::npos;
            i = e;
            continue;
        }
        if (c == '(') depth++;
        if (c == ')' && --depth == 0) return i;
    }
    return std::string::npos;
}

// Splits "a,b" at top-level commas.
std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\'') {
            size_t e = s.find('\'', i + 1);
            if (e == std::string::npos) e = s.size() - 1;
            cur += s.substr(i, e - i + 1);
            i = e;
            continue;
        }
        if (c == '(') depth++;
        if (c == ')') depth--;
        if (c == ',' && depth == 0) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

struct Block {
    bool loop = false;
    std::string text;  // format string (for text blocks)
    std::string expr;  // loop expression
    int limit = 0;
    std::vector<Block> children;
};

// Parses until $loopend() (or the end).
std::vector<Block> parseBlocks(const std::string& s, size_t& i) {
    std::vector<Block> out;
    std::string text;
    auto flush = [&] {
        if (!text.empty()) {
            Block b;
            b.text = text;
            out.push_back(b);
            text.clear();
        }
    };
    while (i < s.size()) {
        if (s.compare(i, 10, "$loopend()") == 0) {
            i += 10;
            flush();
            return out;
        }
        if (s.compare(i, 6, "$loop(") == 0) {
            size_t close = matchParen(s, i + 5);
            if (close != std::string::npos) {
                flush();
                auto args = splitArgs(s.substr(i + 6, close - i - 6));
                Block b;
                b.loop = true;
                b.expr = args.empty() ? "" : args[0];
                if (args.size() > 1) b.limit = int(leadingInt(trim(args[1]), 0));
                i = close + 1;
                b.children = parseBlocks(s, i);
                out.push_back(std::move(b));
                continue;
            }
        }
        text += s[i++];
    }
    flush();
    return out;
}

struct RenderCtx {
    std::string exportDir;
    int total = 0;
    std::map<std::string, std::string> vars;
};

void render(const std::vector<Block>& blocks, const std::vector<const Track*>& set, int counter, RenderCtx& rc,
            std::string& out) {
    for (const auto& b : blocks) {
        if (!b.loop) {
            ScriptEnv env;
            env.track = set.empty() ? nullptr : set[0];
            env.counter = counter;
            env.total = rc.total;
            env.exportDir = rc.exportDir;
            env.vars = &rc.vars;
            out += evalScript(b.text, env);
            continue;
        }
        // Group the current set by the loop expression, sorted by it (stable).
        std::vector<std::pair<std::string, const Track*>> keyed;
        for (const Track* t : set) {
            ScriptEnv env;
            env.track = t;
            env.total = rc.total;
            env.exportDir = rc.exportDir;
            keyed.push_back({evalScript(b.expr, env), t});
        }
        std::stable_sort(keyed.begin(), keyed.end(),
                         [](const auto& x, const auto& y) { return naturalCompare(x.first, y.first) < 0; });
        std::vector<std::vector<const Track*>> groups;
        std::string lastKey;
        for (size_t i = 0; i < keyed.size(); i++) {
            if (i == 0 || keyed[i].first != lastKey) groups.emplace_back();
            groups.back().push_back(keyed[i].second);
            lastKey = keyed[i].first;
        }
        int n = 0;
        for (auto& g : groups) {
            if (b.limit > 0 && int(g.size()) > b.limit) g.resize(size_t(b.limit));
            render(b.children, g, ++n, rc, out);
        }
    }
}

}  // namespace

bool loadExportTemplate(const std::string& path, ExportTemplate& t, std::string& err) {
    std::string s;
    if (!readFile(path, s)) {
        err = "Cannot read \"" + path + "\"";
        return false;
    }
    if (startsWith(s, "\xEF\xBB\xBF")) s = s.substr(3);
    else if (!validUtf8(s)) {
        gchar* u = g_convert(s.data(), gssize(s.size()), "UTF-8", "WINDOWS-1252", nullptr, nullptr, nullptr);
        if (u) {
            s = u;
            g_free(u);
        }
    }
    s = replaceAll(s, "\r\n", "\n");
    t = ExportTemplate();
    t.path = path;
    t.name = stem(path);
    std::string lead = trimLeft(s);
    if (startsWith(lead, "$filename(")) {
        size_t start = s.find("$filename(");
        size_t close = matchParen(s, start + 9);
        if (close != std::string::npos) {
            auto args = splitArgs(s.substr(start + 10, close - start - 10));
            std::string a0 = trim(args.empty() ? "" : args[0]);
            if (a0.find('.') != std::string::npos) {
                t.defaultName = a0;
                t.extension = extension(a0);
            } else if (!a0.empty()) {
                t.extension = a0;
            }
            if (args.size() > 1) t.encoding = asciiLower(trim(args[1]));
            s = s.substr(close + 1);
        }
    }
    t.body = s;
    return true;
}

std::vector<ExportTemplate> listExportTemplates(const std::string& dir) {
    namespace fs = std::filesystem;
    std::vector<ExportTemplate> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (asciiLower(it->path().extension().string()) != ".mte") continue;
        ExportTemplate t;
        std::string err;
        if (loadExportTemplate(it->path().string(), t, err)) out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return naturalCompare(a.name, b.name) < 0; });
    return out;
}

std::string renderExport(const ExportTemplate& t, const std::vector<const Track*>& tracks, const std::string& outPath) {
    size_t i = 0;
    auto blocks = parseBlocks(t.body, i);
    RenderCtx rc;
    rc.exportDir = outPath.empty() ? "" : dirName(outPath);
    rc.total = int(tracks.size());
    std::string out;
    render(blocks, tracks, 1, rc, out);
    return out;
}

bool exportToFile(const ExportTemplate& t, const std::vector<const Track*>& tracks, const std::string& outPath,
                  bool append, bool writeBom, std::string& err) {
    std::string text = renderExport(t, tracks, outPath);
    std::string bytes;
    bool exists = fileExists(outPath);
    if (t.encoding == "ansi" || t.encoding == "latin1" || t.encoding == "iso-8859-1") {
        gchar* c = g_convert_with_fallback(text.data(), gssize(text.size()), "WINDOWS-1252", "UTF-8", "?", nullptr,
                                           nullptr, nullptr);
        bytes = c ? c : text;
        g_free(c);
    } else if (t.encoding == "utf-16" || t.encoding == "utf-16le" || t.encoding == "unicode") {
        gsize n = 0;
        gchar* c = g_convert(text.data(), gssize(text.size()), "UTF-16LE", "UTF-8", nullptr, &n, nullptr);
        if (!(append && exists)) bytes = "\xFF\xFE";
        if (c) bytes.append(c, n);
        g_free(c);
    } else {
        if (writeBom && !(append && exists)) bytes = "\xEF\xBB\xBF";
        bytes += text;
    }
    std::string dir = dirName(outPath);
    if (!isDirectory(dir)) makeDirs(dir);
    std::ofstream f(outPath, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    if (!f) {
        err = "File \"" + outPath + "\" cannot be created.";
        return false;
    }
    f.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(f);
}

}  // namespace at
