#include "script.hpp"

#include <glib.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <functional>
#include <unordered_map>

#include "textutil.hpp"

namespace at {

struct ScriptNode {
    enum Kind { Literal, FieldRef, Call } kind = Literal;
    std::string text;            // literal text, field name or function name (lower case)
    std::vector<ScriptSeq> args; // function arguments
};

namespace {

// ---------------------------------------------------------------------------------------------
// Parser

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    ScriptSeq parseTop() { return parseSeq(false); }

private:
    const std::string& s_;
    size_t i_ = 0;

    static void addLit(ScriptSeq& seq, const std::string& t) {
        if (t.empty()) return;
        if (!seq.empty() && seq.back().kind == ScriptNode::Literal)
            seq.back().text += t;
        else {
            ScriptNode n;
            n.text = t;
            seq.push_back(std::move(n));
        }
    }

    static bool identChar(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }

    // inArgs: stop at ',' or ')' at depth 0 (the caller consumes them).
    ScriptSeq parseSeq(bool inArgs) {
        ScriptSeq seq;
        int depth = 0;
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (inArgs && depth == 0 && (c == ',' || c == ')')) break;
            if (c == '\'') {
                if (i_ + 1 < s_.size() && s_[i_ + 1] == '\'') {
                    addLit(seq, "'");
                    i_ += 2;
                    continue;
                }
                size_t e = s_.find('\'', i_ + 1);
                if (e == std::string::npos) {
                    addLit(seq, s_.substr(i_ + 1));
                    i_ = s_.size();
                } else {
                    addLit(seq, s_.substr(i_ + 1, e - i_ - 1));
                    i_ = e + 1;
                }
                continue;
            }
            if (c == '%') {
                size_t e = s_.find('%', i_ + 1);
                if (e == std::string::npos || e == i_ + 1) {
                    addLit(seq, "%");
                    i_ += (e == i_ + 1) ? 2 : 1;
                    continue;
                }
                std::string name = s_.substr(i_ + 1, e - i_ - 1);
                if (name.find_first_of("$(),'") != std::string::npos) {
                    addLit(seq, "%");
                    i_++;
                    continue;
                }
                ScriptNode n;
                n.kind = ScriptNode::FieldRef;
                n.text = asciiUpper(trim(name));
                seq.push_back(std::move(n));
                i_ = e + 1;
                continue;
            }
            if (c == '$') {
                size_t j = i_ + 1;
                while (j < s_.size() && identChar(s_[j])) j++;
                if (j > i_ + 1 && j < s_.size() && s_[j] == '(') {
                    ScriptNode n;
                    n.kind = ScriptNode::Call;
                    n.text = asciiLower(s_.substr(i_ + 1, j - i_ - 1));
                    i_ = j + 1;
                    // Arguments
                    if (i_ < s_.size() && s_[i_] == ')') {
                        i_++;
                    } else {
                        for (;;) {
                            n.args.push_back(parseSeq(true));
                            if (i_ >= s_.size()) break;  // unterminated: accept what we have
                            if (s_[i_] == ',') {
                                i_++;
                                continue;
                            }
                            if (s_[i_] == ')') {
                                i_++;
                                break;
                            }
                        }
                    }
                    seq.push_back(std::move(n));
                    continue;
                }
                addLit(seq, s_.substr(i_, j - i_));
                i_ = j;
                continue;
            }
            if (inArgs) {
                if (c == '(') depth++;
                if (c == ')') depth--;
            }
            addLit(seq, std::string(1, c));
            i_++;
        }
        return seq;
    }
};

// ---------------------------------------------------------------------------------------------
// Evaluation

struct Val {
    std::string s;
    int cond = -1;  // -1 = plain text, 0 = false, 1 = true (from boolean functions)
    bool truth() const { return cond >= 0 ? cond == 1 : !s.empty(); }
};

Val boolVal(bool b) { return Val{b ? "1" : "0", b ? 1 : 0}; }

std::string evalSeq(const ScriptSeq& seq, const ScriptEnv& env);
Val evalNodeVal(const ScriptNode& n, const ScriptEnv& env);

Val evalSeqVal(const ScriptSeq& seq, const ScriptEnv& env) {
    if (seq.size() == 1) return evalNodeVal(seq[0], env);
    return Val{evalSeq(seq, env)};
}

std::string evalSeq(const ScriptSeq& seq, const ScriptEnv& env) {
    std::string out;
    for (const auto& n : seq) out += evalNodeVal(n, env).s;
    return out;
}

long long num(const std::string& s) { return leadingInt(s, 0); }
std::string str(long long v) { return std::to_string(v); }

GRegex* cachedRegex(const std::string& pattern, bool caseless) {
    thread_local std::unordered_map<std::string, GRegex*> cache;
    std::string key = (caseless ? "i:" : "c:") + pattern;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    GError* err = nullptr;
    // No G_REGEX_OPTIMIZE: with the PCRE2 JIT GLib 2.8x drops the character after a (?!$) lookahead.
    int flags = 0;
    if (caseless) flags |= G_REGEX_CASELESS;
    GRegex* re = g_regex_new(pattern.c_str(), GRegexCompileFlags(flags), GRegexMatchFlags(0), &err);
    if (err) g_error_free(err);
    if (cache.size() > 500) {
        for (auto& [k, r] : cache)
            if (r) g_regex_unref(r);
        cache.clear();
    }
    cache[key] = re;
    return re;
}

}  // namespace

// Mp3tag uses $1 for groups in replacements; GRegex wants \1. A literal '$' stays.
std::string regexReplacement(const std::string& r) {
    std::string out;
    for (size_t i = 0; i < r.size(); i++) {
        if (r[i] == '$' && i + 1 < r.size() && r[i + 1] >= '0' && r[i + 1] <= '9') {
            out += "\\g<";
            size_t j = i + 1;
            while (j < r.size() && r[j] >= '0' && r[j] <= '9' && j < i + 3) out += r[j++];
            out += ">";
            i = j - 1;
        } else {
            out += r[i];
        }
    }
    return out;
}

std::string regexReplace(const std::string& s, const std::string& pattern, const std::string& repl, bool caseless,
                         bool* ok) {
    GRegex* re = cachedRegex(pattern, caseless);
    if (!re) {
        if (ok) *ok = false;
        return s;
    }
    if (ok) *ok = true;
    GError* err = nullptr;
    std::string rr = regexReplacement(repl);
    gchar* r = g_regex_replace(re, s.c_str(), gssize(s.size()), 0, rr.c_str(), GRegexMatchFlags(0), &err);
    if (err) {
        g_error_free(err);
        if (ok) *ok = false;
        return s;
    }
    std::string out = r ? r : s;
    g_free(r);
    return out;
}

bool regexMatch(const std::string& s, const std::string& pattern, bool caseless) {
    GRegex* re = cachedRegex(pattern, caseless);
    if (!re) return false;
    return g_regex_match(re, s.c_str(), GRegexMatchFlags(0), nullptr);
}

std::string sanitizeFilenamePart(const std::string& s, bool windowsSafe, const std::string& replacement) {
    std::string out;
    for (char c : s) {
        bool bad = c == '/' || c == '\0';
        if (windowsSafe && (c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|'))
            bad = true;
        if (bad) {
            if (c == ':' && replacement.empty()) out += " -";  // "Title: Sub" -> "Title - Sub"
            else out += replacement;
        } else if ((unsigned char)c < 0x20) {
            // control characters never belong in file names
        } else {
            out += c;
        }
    }
    out = replaceAll(out, "  -", " -");
    if (windowsSafe) {
        // Windows does not allow trailing dots or spaces.
        while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    }
    return out;
}

namespace {

std::string valuesOf(const std::string& name, const ScriptEnv& env, const std::string& sep) {
    if (!env.track) return "";
    const auto* v = env.track->fields.values(name);
    if (!v) return "";
    std::string r = join(*v, sep);
    if (env.filenameMode) r = replaceAll(r, "/", env.folderSepReplacement);
    return r;
}

std::string infoValue(const std::string& n, const ScriptEnv& env) {
    const Track* t = env.track;
    if (n == "_COUNTER") return str(env.counter);
    if (n == "_TOTAL_FILES") return str(env.total);
    if (n == "_APP") return "Audio Tagger";
    if (n == "_DATE") return fmtTime((long long)std::time(nullptr), "%Y-%m-%d");
    if (n == "_TIME") return fmtTime((long long)std::time(nullptr), "%H:%M:%S");
    if (n == "_WORKINGPATH" || n == "_WORKINGDIR") return env.workingDir;
    if (n == "_NEWLINE") return "\n";
    if (n == "_TAB") return "\t";
    if (!t) return "";
    const std::string& p = t->path;
    if (n == "_PATH") return p;
    if (n == "_FILENAME") return stem(p);
    if (n == "_FILENAME_EXT") return baseName(p);
    if (n == "_EXTENSION" || n == "_EXT") return extension(p);
    if (n == "_FOLDERPATH") return dirName(p) + "/";
    if (n == "_DIRECTORY") return baseName(dirName(p));
    if (n == "_PARENT_DIRECTORY") return baseName(dirName(dirName(p)));
    if (n == "_FILENAME_REL") return env.exportDir.empty() ? p : relativePath(p, env.exportDir);
    if (n == "_BITRATE") return t->info.bitrate ? str(t->info.bitrate) : "";
    if (n == "_SAMPLERATE" || n == "_FREQUENCY") return t->info.sampleRate ? str(t->info.sampleRate) : "";
    if (n == "_CHANNELS") return t->info.channels ? str(t->info.channels) : "";
    if (n == "_MODE") return t->info.mode;
    if (n == "_BITSPERSAMPLE" || n == "_BITS_PER_SAMPLE") return t->info.bitsPerSample ? str(t->info.bitsPerSample) : "";
    if (n == "_LENGTH") return fmtDuration(t->info.length);
    if (n == "_LENGTH_SECONDS") return str((long long)(t->info.length + 0.5));
    if (n == "_LENGTH_MS") return str((long long)(t->info.length * 1000 + 0.5));
    if (n == "_CODEC") return t->info.codec;
    if (n == "_FORMAT" || n == "_FILETYPE") return t->info.format;
    if (n == "_VBR") return t->info.vbr ? "VBR" : "CBR";
    if (n == "_TAG" || n == "_TAG_READ") return t->tagTypes;
    if (n == "_FILE_SIZE") return fmtSize(t->fileSize);
    if (n == "_FILE_SIZE_BYTES") return str(t->fileSize);
    if (n == "_FILE_SIZE_KB") return str(t->fileSize / 1024);
    if (n == "_FILE_SIZE_MB") {
        char b[32];
        std::snprintf(b, sizeof b, "%.2f", t->fileSize / 1048576.0);
        return b;
    }
    if (n == "_FILE_MOD_DATE") return fmtTime(t->mtime, "%Y-%m-%d");
    if (n == "_FILE_MOD_TIME") return fmtTime(t->mtime, "%H:%M:%S");
    if (n == "_FILE_MOD_DATETIME") return fmtTime(t->mtime, "%Y-%m-%d %H:%M:%S");
    if (n == "_FILE_CREATE_DATE") return fmtTime(t->ctime, "%Y-%m-%d");
    if (n == "_FILE_CREATE_TIME") return fmtTime(t->ctime, "%H:%M:%S");
    if (n == "_CRC") {
        uint32_t c;
        if (!fileCrc32(p, c)) return "";
        char b[16];
        std::snprintf(b, sizeof b, "%08X", c);
        return b;
    }
    if (n == "_COVERS" || n == "_PICTURES") {
        std::vector<std::string> parts;
        for (const auto& pic : t->pictures) {
            int w = 0, h = 0;
            std::string s = pictureTypeName(pic.type);
            if (imageSize(pic.data, w, h)) s += " (" + str(w) + "x" + str(h) + ")";
            parts.push_back(s);
        }
        return join(parts, ", ");
    }
    if (n == "_COVER_COUNT" || n == "_PICTURE_COUNT") return t->pictures.empty() ? "" : str((long long)t->pictures.size());
    if (n == "_COVER_SIZE") {
        int w, h;
        if (!t->pictures.empty() && imageSize(t->pictures[0].data, w, h)) return str(w) + "x" + str(h);
        return "";
    }
    if (n == "_COVER_MIMETYPE") return t->pictures.empty() ? "" : t->pictures[0].mime;
    if (n == "_FIELDS") {
        std::vector<std::string> names;
        for (const auto& f : t->fields.list()) names.push_back(f.name);
        return join(names, ", ");
    }
    return "";
}

using Fn = std::function<Val(const std::vector<ScriptSeq>&, const ScriptEnv&)>;

std::string arg(const std::vector<ScriptSeq>& a, size_t i, const ScriptEnv& env) {
    return i < a.size() ? evalSeq(a[i], env) : "";
}

const std::unordered_map<std::string, Fn>& functions() {
    static const std::unordered_map<std::string, Fn> f = [] {
        std::unordered_map<std::string, Fn> m;
        auto A = [](const std::vector<ScriptSeq>& a, size_t i, const ScriptEnv& e) { return arg(a, i, e); };
        // Control flow
        m["if"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            if (a.empty()) return Val{};
            bool c = evalSeqVal(a[0], e).truth();
            if (c) return a.size() > 1 ? evalSeqVal(a[1], e) : Val{};
            return a.size() > 2 ? evalSeqVal(a[2], e) : Val{};
        };
        m["if2"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            Val v = a.empty() ? Val{} : evalSeqVal(a[0], e);
            if (v.truth()) return v;
            return a.size() > 1 ? evalSeqVal(a[1], e) : Val{};
        };
        m["if3"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            for (size_t i = 0; i + 1 < a.size(); i++) {
                Val v = evalSeqVal(a[i], e);
                if (v.truth()) return v;
            }
            return a.empty() ? Val{} : evalSeqVal(a.back(), e);
        };
        m["ifgreater"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            bool g = num(A(a, 0, e)) > num(A(a, 1, e));
            return Val{A(a, g ? 2 : 3, e)};
        };
        m["iflonger"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            bool g = (long long)u8len(A(a, 0, e)) > num(A(a, 1, e));
            return Val{A(a, g ? 2 : 3, e)};
        };
        m["ifequal"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            bool g = num(A(a, 0, e)) == num(A(a, 1, e));
            return Val{A(a, g ? 2 : 3, e)};
        };
        // Boolean
        m["not"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return boolVal(a.empty() || !evalSeqVal(a[0], e).truth());
        };
        m["and"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            for (const auto& x : a)
                if (!evalSeqVal(x, e).truth()) return boolVal(false);
            return boolVal(!a.empty());
        };
        m["or"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            for (const auto& x : a)
                if (evalSeqVal(x, e).truth()) return boolVal(true);
            return boolVal(false);
        };
        m["xor"] = [](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            bool r = false;
            for (const auto& x : a) r ^= evalSeqVal(x, e).truth();
            return boolVal(r);
        };
        m["eql"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(A(a, 0, e) == A(a, 1, e)); };
        m["neql"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(A(a, 0, e) != A(a, 1, e)); };
        m["grtr"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) > num(A(a, 1, e))); };
        m["geql"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) >= num(A(a, 1, e))); };
        m["less"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) < num(A(a, 1, e))); };
        m["leql"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) <= num(A(a, 1, e))); };
        m["isdigit"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e);
            return boolVal(!s.empty() && s[0] >= '0' && s[0] <= '9');
        };
        m["isnumber"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(isNumber(A(a, 0, e))); };
        m["odd"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) % 2 != 0); };
        m["even"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return boolVal(num(A(a, 0, e)) % 2 == 0); };
        m["regmatch"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return boolVal(regexMatch(A(a, 0, e), A(a, 1, e), num(A(a, 2, e)) != 0));
        };
        // Strings
        m["len"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{str((long long)u8len(A(a, 0, e)))}; };
        m["left"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{u8substr(A(a, 0, e), 0, std::max(0LL, num(A(a, 1, e))))};
        };
        m["right"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e);
            long long n = std::max(0LL, num(A(a, 1, e))), l = (long long)u8len(s);
            return Val{u8substr(s, long(std::max(0LL, l - n)))};
        };
        m["mid"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            long long st = num(A(a, 1, e));
            long long n = a.size() > 2 ? num(A(a, 2, e)) : -1;
            return Val{u8substr(A(a, 0, e), long(std::max(0LL, st - 1)), long(n))};
        };
        m["cutleft"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{u8substr(A(a, 0, e), long(std::max(0LL, num(A(a, 1, e)))))};
        };
        m["cutright"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e);
            long long l = (long long)u8len(s) - num(A(a, 1, e));
            return Val{u8substr(s, 0, long(std::max(0LL, l)))};
        };
        m["repeat"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e), r;
            long long n = std::min(10000LL, num(A(a, 1, e)));
            for (long long i = 0; i < n; i++) r += s;
            return Val{r};
        };
        m["replace"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e);
            for (size_t i = 1; i + 1 < a.size(); i += 2) s = replaceAll(s, A(a, i, e), A(a, i + 1, e));
            return Val{s};
        };
        m["regexp"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{regexReplace(A(a, 0, e), A(a, 1, e), A(a, 2, e), num(A(a, 3, e)) != 0, nullptr)};
        };
        m["upper"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{toUpper(A(a, 0, e))}; };
        m["lower"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{toLower(A(a, 0, e))}; };
        m["caps"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{a.size() > 1 ? capsMixed(A(a, 0, e), A(a, 1, e)) : capsMixed(A(a, 0, e))};
        };
        m["caps2"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{a.size() > 1 ? capsFirst(A(a, 0, e), A(a, 1, e)) : capsFirst(A(a, 0, e))};
        };
        m["caps3"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{capsSentence(A(a, 0, e))}; };
        auto trimChars = [](std::string s, const std::string& c, bool l, bool r) {
            if (c.empty()) return l && r ? trim(s) : l ? trimLeft(s) : trimRight(s);
            if (r)
                while (!s.empty() && c.find(s.back()) != std::string::npos) s.pop_back();
            if (l) {
                size_t i = 0;
                while (i < s.size() && c.find(s[i]) != std::string::npos) i++;
                s = s.substr(i);
            }
            return s;
        };
        m["trim"] = [A, trimChars](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{trimChars(A(a, 0, e), A(a, 1, e), true, true)};
        };
        m["trimleft"] = [A, trimChars](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{trimChars(A(a, 0, e), A(a, 1, e), true, false)};
        };
        m["trimright"] = [A, trimChars](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{trimChars(A(a, 0, e), A(a, 1, e), false, true)};
        };
        m["strstr"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e), f = A(a, 1, e);
            size_t p = f.empty() ? std::string::npos : s.find(f);
            return Val{p == std::string::npos ? "0" : str((long long)u8len(s.substr(0, p)) + 1)};
        };
        m["strrstr"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string s = A(a, 0, e), f = A(a, 1, e);
            size_t p = f.empty() ? std::string::npos : s.rfind(f);
            return Val{p == std::string::npos ? "0" : str((long long)u8len(s.substr(0, p)) + 1)};
        };
        m["strchr"] = m["strstr"];
        m["strrchr"] = m["strrstr"];
        m["num"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            long long v = num(A(a, 0, e));
            long long w = std::min(64LL, std::max(0LL, num(A(a, 1, e))));
            std::string s = str(v < 0 ? -v : v);
            while ((long long)s.size() < w) s = "0" + s;
            return Val{(v < 0 ? "-" : "") + s};
        };
        m["longest"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string best;
            for (size_t i = 0; i < a.size(); i++) {
                std::string s = A(a, i, e);
                if (u8len(s) > u8len(best)) best = s;
            }
            return Val{best};
        };
        m["shortest"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string best;
            bool first = true;
            for (size_t i = 0; i < a.size(); i++) {
                std::string s = A(a, i, e);
                if (first || u8len(s) < u8len(best)) best = s;
                first = false;
            }
            return Val{best};
        };
        m["directory"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string p = A(a, 0, e);
            long long n = a.size() > 1 ? std::max(1LL, num(A(a, 1, e))) : 1;
            std::string d = dirName(p);
            for (long long i = 1; i < n; i++) d = dirName(d);
            return Val{baseName(d)};
        };
        m["validate"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return Val{sanitizeFilenamePart(A(a, 0, e), true, a.size() > 1 ? A(a, 1, e) : "_")};
        };
        m["char"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            long long c = num(A(a, 0, e));
            if (c <= 0 || c > 0x10FFFF) return Val{};
            char b[8];
            int n = g_unichar_to_utf8(gunichar(c), b);
            return Val{std::string(b, size_t(n))};
        };
        m["hex"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            char b[32];
            std::snprintf(b, sizeof b, "%llX", num(A(a, 0, e)));
            return Val{b};
        };
        m["urlencode"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            gchar* r = g_uri_escape_string(A(a, 0, e).c_str(), nullptr, FALSE);
            std::string s = r;
            g_free(r);
            return Val{s};
        };
        m["ansi"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            gchar* r = g_str_to_ascii(A(a, 0, e).c_str(), "C");
            std::string s = r;
            g_free(r);
            return Val{s};
        };
        m["fmtnum"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            // Thousands separators: $fmtnum(1234567) -> 1,234,567
            std::string s = str(num(A(a, 0, e)));
            std::string sep = a.size() > 1 ? A(a, 1, e) : ",";
            std::string out;
            int start = s[0] == '-' ? 1 : 0;
            for (size_t i = 0; i < s.size(); i++) {
                out += s[i];
                size_t left = s.size() - i - 1;
                if (int(i) >= start && left > 0 && left % 3 == 0) out += sep;
            }
            return Val{out};
        };
        // Arithmetic
        auto fold = [A](std::function<long long(long long, long long)> op) {
            return [A, op](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
                if (a.empty()) return Val{"0"};
                long long r = num(A(a, 0, e));
                for (size_t i = 1; i < a.size(); i++) r = op(r, num(A(a, i, e)));
                return Val{str(r)};
            };
        };
        m["add"] = fold([](long long x, long long y) { return x + y; });
        m["sub"] = fold([](long long x, long long y) { return x - y; });
        m["mul"] = fold([](long long x, long long y) { return x * y; });
        m["div"] = fold([](long long x, long long y) { return y ? x / y : 0; });
        m["mod"] = fold([](long long x, long long y) { return y ? x % y : 0; });
        m["max"] = fold([](long long x, long long y) { return std::max(x, y); });
        m["min"] = fold([](long long x, long long y) { return std::min(x, y); });
        m["abs"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{str(std::llabs(num(A(a, 0, e))))}; };
        m["neg"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) { return Val{str(-num(A(a, 0, e)))}; };
        m["muldiv"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            long long c = num(A(a, 2, e));
            return Val{c ? str(num(A(a, 0, e)) * num(A(a, 1, e)) / c) : "0"};
        };
        // Metadata
        m["meta"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string f = asciiUpper(A(a, 0, e));
            if (a.size() > 1) {
                long long n = num(A(a, 1, e));
                const auto* v = e.track ? e.track->fields.values(f) : nullptr;
                if (!v || n < 1 || size_t(n) > v->size()) return Val{};
                return Val{(*v)[size_t(n - 1)]};
            }
            return Val{valuesOf(f, e, ", ")};
        };
        m["meta_sep"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string f = asciiUpper(A(a, 0, e));
            std::string sep = A(a, 1, e);
            const auto* v = e.track ? e.track->fields.values(f) : nullptr;
            if (!v) return Val{};
            if (a.size() > 2 && v->size() > 1) {
                std::vector<std::string> head(v->begin(), v->end() - 1);
                return Val{join(head, sep) + A(a, 2, e) + v->back()};
            }
            return Val{join(*v, sep)};
        };
        m["meta_num"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            const auto* v = e.track ? e.track->fields.values(asciiUpper(A(a, 0, e))) : nullptr;
            return Val{str(v ? (long long)v->size() : 0)};
        };
        m["istag"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            return boolVal(e.track && e.track->fields.has(asciiUpper(A(a, 0, e))));
        };
        // Variables
        m["put"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            std::string v = A(a, 1, e);
            if (e.vars) (*e.vars)[A(a, 0, e)] = v;
            return Val{v};
        };
        m["puts"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            if (e.vars) (*e.vars)[A(a, 0, e)] = A(a, 1, e);
            return Val{};
        };
        m["get"] = [A](const std::vector<ScriptSeq>& a, const ScriptEnv& e) {
            if (!e.vars) return Val{};
            auto it = e.vars->find(A(a, 0, e));
            return Val{it == e.vars->end() ? "" : it->second};
        };
        return m;
    }();
    return f;
}

Val evalNodeVal(const ScriptNode& n, const ScriptEnv& env) {
    switch (n.kind) {
    case ScriptNode::Literal: return Val{n.text};
    case ScriptNode::FieldRef: return Val{fieldValue(n.text, env)};
    case ScriptNode::Call: {
        const auto& fs = functions();
        auto it = fs.find(n.text);
        if (it == fs.end()) {
            // Unknown function: output it unchanged so the mistake is visible.
            std::string s = "$" + n.text + "(";
            for (size_t i = 0; i < n.args.size(); i++) {
                if (i) s += ",";
                s += evalSeq(n.args[i], env);
            }
            return Val{s + ")"};
        }
        return it->second(n.args, env);
    }
    }
    return Val{};
}

void collectFields(const ScriptSeq& seq, std::vector<std::string>& out) {
    for (const auto& n : seq) {
        if (n.kind == ScriptNode::FieldRef && !n.text.empty() && n.text[0] != '_') {
            if (std::find(out.begin(), out.end(), n.text) == out.end()) out.push_back(n.text);
        }
        for (const auto& a : n.args) collectFields(a, out);
    }
}

}  // namespace

std::string fieldValue(const std::string& name, const ScriptEnv& env) {
    if (env.extra) {
        auto it = env.extra->find(name);
        if (it != env.extra->end()) return it->second;
    }
    if (!name.empty() && name[0] == '_') return infoValue(name, env);
    return valuesOf(name, env, env.filenameMode ? ", " : kMultiSep);
}

Script::Script(const std::string& source) : src_(source) {
    Parser p(source);
    seq_ = std::make_shared<ScriptSeq>(p.parseTop());
}

std::string Script::eval(const ScriptEnv& env) const { return seq_ ? evalSeq(*seq_, env) : ""; }

std::vector<std::string> Script::referencedFields() const {
    std::vector<std::string> out;
    if (seq_) collectFields(*seq_, out);
    return out;
}

bool Script::isPlainField(std::string& field) const {
    if (!seq_ || seq_->size() != 1 || (*seq_)[0].kind != ScriptNode::FieldRef) return false;
    field = (*seq_)[0].text;
    return !field.empty() && field[0] != '_';
}

std::string evalScript(const std::string& source, const ScriptEnv& env) {
    thread_local std::unordered_map<std::string, Script> cache;
    auto it = cache.find(source);
    if (it == cache.end()) {
        if (cache.size() > 1000) cache.clear();
        it = cache.emplace(source, Script(source)).first;
    }
    return it->second.eval(env);
}

const std::vector<FunctionHelp>& scriptFunctions() {
    static const std::vector<FunctionHelp> h = {
        {"$if(x,y,z)", "y if x is true (or not empty), else z"},
        {"$if2(x,y)", "x if not empty, else y"},
        {"$if3(a,b,...,else)", "first non-empty argument, else the last"},
        {"$ifgreater(n1,n2,y,z)", "y if number n1 > n2, else z"},
        {"$iflonger(s,n,y,z)", "y if s is longer than n characters, else z"},
        {"$not(x)", "logical not"},
        {"$and(x,y,...)", "true if all are true"},
        {"$or(x,y,...)", "true if any is true"},
        {"$xor(x,y,...)", "exclusive or"},
        {"$eql(x,y)", "true if x equals y"},
        {"$neql(x,y)", "true if x differs from y"},
        {"$grtr(x,y)", "true if number x > y"},
        {"$geql(x,y)", "true if number x >= y"},
        {"$less(x,y)", "true if number x < y"},
        {"$leql(x,y)", "true if number x <= y"},
        {"$isdigit(x)", "true if x starts with a digit"},
        {"$odd(n)", "true if n is odd"},
        {"$even(n)", "true if n is even"},
        {"$regmatch(s,expr[,ignorecase])", "true if the regular expression matches"},
        {"$len(s)", "length in characters"},
        {"$left(s,n)", "first n characters"},
        {"$right(s,n)", "last n characters"},
        {"$mid(s,start,n)", "n characters from position start (1-based)"},
        {"$cutLeft(s,n)", "removes the first n characters"},
        {"$cutRight(s,n)", "removes the last n characters"},
        {"$repeat(s,n)", "s repeated n times"},
        {"$replace(s,from,to[,from2,to2...])", "replaces text"},
        {"$regexp(s,expr,repl[,ignorecase])", "replaces with a regular expression ($1 = group 1)"},
        {"$upper(s)", "UPPER CASE"},
        {"$lower(s)", "lower case"},
        {"$caps(s[,chars])", "Mixed Case, words begin after space or chars"},
        {"$caps2(s[,chars])", "first letter of each word upper, rest unchanged"},
        {"$caps3(s)", "Sentence case"},
        {"$trim(s[,chars])", "removes spaces (or chars) at both ends"},
        {"$trimLeft(s[,chars])", "removes leading spaces (or chars)"},
        {"$trimRight(s[,chars])", "removes trailing spaces (or chars)"},
        {"$strstr(s,find)", "position of find in s (1-based, 0 = not found)"},
        {"$strrstr(s,find)", "last position of find in s"},
        {"$num(n,len)", "number padded with zeros to len digits"},
        {"$fmtnum(n[,sep])", "number with thousands separators"},
        {"$longest(a,b,...)", "longest argument"},
        {"$shortest(a,b,...)", "shortest argument"},
        {"$directory(path[,n])", "name of the n-th parent directory"},
        {"$validate(s[,c])", "replaces characters not allowed in file names with c"},
        {"$char(n)", "unicode character n"},
        {"$hex(n)", "number in hexadecimal"},
        {"$urlencode(s)", "percent-encodes s"},
        {"$ansi(s)", "transliterates to plain ASCII"},
        {"$add(x,y,...)", "sum"},
        {"$sub(x,y,...)", "difference"},
        {"$mul(x,y,...)", "product"},
        {"$div(x,y,...)", "integer division"},
        {"$mod(x,y)", "remainder"},
        {"$muldiv(x,y,z)", "x*y/z"},
        {"$abs(x)", "absolute value"},
        {"$neg(x)", "-x"},
        {"$max(x,y,...)", "largest number"},
        {"$min(x,y,...)", "smallest number"},
        {"$meta(field[,n])", "all values of field separated by ', ' (or the n-th)"},
        {"$meta_sep(field,sep[,lastsep])", "all values of field separated by sep"},
        {"$meta_num(field)", "number of values of field"},
        {"$istag(field)", "true if the field exists"},
        {"$put(var,value)", "stores value in var and returns it"},
        {"$puts(var,value)", "stores value in var silently"},
        {"$get(var)", "value of var"},
    };
    return h;
}

const std::vector<FunctionHelp>& infoFields() {
    static const std::vector<FunctionHelp> h = {
        {"%_filename%", "file name without extension"},
        {"%_filename_ext%", "file name with extension"},
        {"%_extension%", "file extension"},
        {"%_path%", "full path"},
        {"%_folderpath%", "directory path with trailing /"},
        {"%_directory%", "name of the directory"},
        {"%_parent_directory%", "name of the parent directory"},
        {"%_filename_rel%", "path relative to the export file"},
        {"%_workingpath%", "current working directory"},
        {"%_codec%", "codec (MPEG-1 Layer 3, FLAC, ...)"},
        {"%_format%", "file format (MP3, FLAC, ...)"},
        {"%_bitrate%", "bitrate in kbit/s"},
        {"%_samplerate%", "sample rate in Hz"},
        {"%_channels%", "number of channels"},
        {"%_mode%", "channel mode"},
        {"%_bitspersample%", "bits per sample"},
        {"%_vbr%", "VBR or CBR"},
        {"%_length%", "length (m:ss)"},
        {"%_length_seconds%", "length in seconds"},
        {"%_tag%", "tag types in the file"},
        {"%_file_size%", "file size (formatted)"},
        {"%_file_size_bytes%", "file size in bytes"},
        {"%_file_mod_date%", "modification date"},
        {"%_file_mod_time%", "modification time"},
        {"%_file_create_date%", "status change date"},
        {"%_covers%", "embedded pictures"},
        {"%_cover_size%", "size of the first picture"},
        {"%_crc%", "CRC32 of the file"},
        {"%_counter%", "running number"},
        {"%_total_files%", "number of files"},
        {"%_date%", "current date"},
        {"%_time%", "current time"},
        {"%_app%", "program name"},
    };
    return h;
}

}  // namespace at
