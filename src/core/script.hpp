// Mp3tag-compatible format strings ("scripting"): %field% placeholders, %_info% fields, $functions(...)
// and 'quoted' literals. Used by columns, converters, actions, the filter and export templates.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "track.hpp"

namespace at {

struct ScriptEnv {
    const Track* track = nullptr;
    int counter = 0;  // %_counter% (1-based)
    int total = 0;    // %_total_files%
    // Tag - Filename: '/' inside tag values is replaced, multiple values are joined with ", ".
    bool filenameMode = false;
    std::string folderSepReplacement = "-";
    std::string exportDir;   // base for %_filename_rel%
    std::string workingDir;  // %_workingpath%
    std::map<std::string, std::string>* vars = nullptr;  // $put / $get storage
    const std::map<std::string, std::string>* extra = nullptr;  // additional %name% values (upper case keys)
};

struct ScriptNode;
using ScriptSeq = std::vector<ScriptNode>;

class Script {
public:
    Script() = default;
    explicit Script(const std::string& source);
    std::string eval(const ScriptEnv& env) const;
    const std::string& source() const { return src_; }
    // Field names referenced as %name% (upper case, without info fields).
    std::vector<std::string> referencedFields() const;
    // True if the script is exactly one %field% (so it can be written back, e.g. an editable column).
    bool isPlainField(std::string& field) const;

private:
    std::string src_;
    std::shared_ptr<ScriptSeq> seq_;
};

// Compiles (cached per thread) and evaluates.
std::string evalScript(const std::string& source, const ScriptEnv& env);

// Value of one %name% placeholder (tag field or %_info% field).
std::string fieldValue(const std::string& name, const ScriptEnv& env);

struct FunctionHelp {
    const char* syntax;
    const char* description;
};
const std::vector<FunctionHelp>& scriptFunctions();
const std::vector<FunctionHelp>& infoFields();

// PCRE regular expressions (GRegex). Replacements accept $1 and \1 for groups, \u \l \U \L \E for case.
std::string regexReplace(const std::string& s, const std::string& pattern, const std::string& repl, bool caseless,
                         bool* ok);
bool regexMatch(const std::string& s, const std::string& pattern, bool caseless);

// Replaces characters that are not allowed in file names on the chosen system.
std::string sanitizeFilenamePart(const std::string& s, bool windowsSafe, const std::string& replacement = "");

}  // namespace at
