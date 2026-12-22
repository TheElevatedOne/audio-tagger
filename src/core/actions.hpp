// Actions and action groups (Mp3tag "Actions", Alt+6). Groups are stored one per file as
// <config>/actions/<name>.mta in an INI layout ([#n] sections with T=type, F=field, 1=..., 2=...).
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "convert.hpp"
#include "track.hpp"

namespace at {

enum class ActionType {
    Replace = 2,
    ReplaceRegex = 7,
    CaseConversion = 1,
    FormatValue = 4,
    GuessValues = 5,
    RemoveFields = 9,
    RemoveFieldsExcept = 20,
    SplitField = 21,
    MergeFields = 22,
    RemoveDuplicates = 23,
    ImportCover = 24,
    ExportCover = 25,
    ImportText = 26,
    SetCoverProperties = 27,
    AdjustCover = 28,
    ExportText = 29,
};

enum class CaseMode { Lower = 0, Upper = 1, Mixed = 2, Sentence = 3, FirstUpper = 4 };

struct Action {
    ActionType type = ActionType::Replace;
    std::string field = "_ALL";  // field name, "_ALL" (every text field), list "A;B" for remove fields
    std::string p1, p2;          // meaning depends on the type (see actionDescription)
    bool caseSensitive = false;
    bool wholeWord = false;
    int mode = 0;                // CaseMode, picture type, cover quality...
    std::string chars = " ([{\"-/";  // case conversion: words begin after these
    bool flag = false;           // import cover: delete existing; split/merge: n/a
};

struct ActionGroup {
    std::string name;
    std::vector<Action> actions;
};

struct ActionTypeInfo {
    ActionType type;
    const char* name;
};
const std::vector<ActionTypeInfo>& actionTypes();
std::string actionTypeName(ActionType t);
std::string actionDescription(const Action& a);  // "Replace 'x' -> 'y' in TITLE"

struct ActionContext {
    int counter = 1;
    int total = 1;
    std::string newPath;  // set by Format value on _FILENAME / _DIRECTORY / _PATH
    RenameOptions rename;
    std::vector<std::string> warnings;
};

// Applies one action to the in-memory track. Returns true if anything changed.
bool applyAction(const Action& a, Track& t, ActionContext& ctx);

struct ActionRunResult {
    int changed = 0;
    int renamed = 0;
    std::vector<std::string> errors;
};
// Applies the actions to every track, writes tags and performs renames.
ActionRunResult runActions(const std::vector<Action>& actions, std::vector<Track*>& tracks, const WriteOptions& wopt,
                           const RenameOptions& ropt, const std::function<void(size_t, size_t)>& progress = nullptr);

// .mta files
bool loadActionGroup(const std::string& path, ActionGroup& g);
bool saveActionGroup(const std::string& path, const ActionGroup& g);
std::vector<ActionGroup> loadActionGroups(const std::string& dir);  // sorted by name

}  // namespace at
