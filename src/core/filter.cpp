#include "filter.hpp"

#include <vector>

#include "script.hpp"
#include "textutil.hpp"

namespace at {

struct FilterNode {
    enum Kind { And, Or, Not, Cond, Text } kind = Text;
    std::shared_ptr<FilterNode> a, b;
    std::string operand;  // script for the left side
    std::string op;       // HAS IS MATCHES PRESENT MISSING GREATER LESS EQUAL
    std::string value;
};

namespace {

struct Tok {
    std::string text;
    bool quoted = false;
};

std::vector<Tok> tokenize(const std::string& s) {
    std::vector<Tok> out;
    size_t i = 0;
    while (i < s.size()) {
        char c = s[i];
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }
        if (c == '(' || c == ')') {
            out.push_back({std::string(1, c), false});
            i++;
            continue;
        }
        if (c == '"') {
            std::string t;
            i++;
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '"') i++;
                t += s[i++];
            }
            i++;
            out.push_back({t, true});
            continue;
        }
        std::string t;
        // A word may contain a complete script like $len(%title%) including parentheses.
        int depth = 0;
        while (i < s.size()) {
            char d = s[i];
            if (depth == 0 && (d == ' ' || d == '\t' || d == ')')) break;
            if (d == '(') {
                if (depth == 0 && t.empty()) break;
                depth++;
            }
            if (d == ')') depth--;
            t += d;
            i++;
        }
        if (t.empty()) {
            t = std::string(1, s[i]);
            i++;
        }
        out.push_back({t, false});
    }
    return out;
}

bool isOp(const Tok& t) {
    if (t.quoted) return false;
    std::string u = asciiUpper(t.text);
    return u == "HAS" || u == "IS" || u == "MATCHES" || u == "PRESENT" || u == "MISSING" || u == "GREATER" ||
           u == "LESS" || u == "EQUAL" || u == "ABSENT";
}

bool isKw(const Tok& t, const char* kw) { return !t.quoted && asciiUpper(t.text) == kw; }

class FParser {
public:
    explicit FParser(std::vector<Tok> t) : t_(std::move(t)) {}
    std::shared_ptr<FilterNode> parse(std::string& err) {
        auto n = parseOr(err);
        if (err.empty() && i_ < t_.size()) err = "Unexpected \"" + t_[i_].text + "\"";
        return n;
    }

private:
    std::vector<Tok> t_;
    size_t i_ = 0;

    bool at(const char* kw) const { return i_ < t_.size() && isKw(t_[i_], kw); }

    std::shared_ptr<FilterNode> bin(FilterNode::Kind k, std::shared_ptr<FilterNode> a, std::shared_ptr<FilterNode> b) {
        auto n = std::make_shared<FilterNode>();
        n->kind = k;
        n->a = std::move(a);
        n->b = std::move(b);
        return n;
    }

    std::shared_ptr<FilterNode> parseOr(std::string& err) {
        auto l = parseAnd(err);
        while (err.empty() && at("OR")) {
            i_++;
            l = bin(FilterNode::Or, l, parseAnd(err));
        }
        return l;
    }

    std::shared_ptr<FilterNode> parseAnd(std::string& err) {
        auto l = parseNot(err);
        while (err.empty() && i_ < t_.size()) {
            if (at("AND")) {
                i_++;
                l = bin(FilterNode::And, l, parseNot(err));
            } else if (!at("OR") && !(t_[i_].text == ")" && !t_[i_].quoted)) {
                // Implicit AND between consecutive conditions
                l = bin(FilterNode::And, l, parseNot(err));
            } else {
                break;
            }
        }
        return l;
    }

    std::shared_ptr<FilterNode> parseNot(std::string& err) {
        if (at("NOT")) {
            i_++;
            auto n = std::make_shared<FilterNode>();
            n->kind = FilterNode::Not;
            n->a = parseNot(err);
            return n;
        }
        return parsePrimary(err);
    }

    std::shared_ptr<FilterNode> parsePrimary(std::string& err) {
        if (i_ >= t_.size()) {
            err = "Incomplete filter expression";
            return nullptr;
        }
        if (!t_[i_].quoted && t_[i_].text == "(") {
            i_++;
            auto n = parseOr(err);
            if (i_ < t_.size() && t_[i_].text == ")" && !t_[i_].quoted)
                i_++;
            else if (err.empty())
                err = "Missing \")\"";
            return n;
        }
        auto n = std::make_shared<FilterNode>();
        Tok first = t_[i_++];
        if (i_ < t_.size() && isOp(t_[i_])) {
            n->kind = FilterNode::Cond;
            std::string operand = first.text;
            if (operand.find('%') == std::string::npos && operand.find('$') == std::string::npos)
                operand = "%" + operand + "%";
            n->operand = operand;
            n->op = asciiUpper(t_[i_++].text);
            if (n->op == "ABSENT") n->op = "MISSING";
            if (n->op != "PRESENT" && n->op != "MISSING") {
                if (i_ >= t_.size()) {
                    err = "Missing value after " + n->op;
                    return n;
                }
                n->value = t_[i_++].text;
            }
            return n;
        }
        n->kind = FilterNode::Text;
        n->value = first.text;
        return n;
    }
};

bool evalNode(const FilterNode* n, const Track& t) {
    if (!n) return true;
    switch (n->kind) {
    case FilterNode::And: return evalNode(n->a.get(), t) && evalNode(n->b.get(), t);
    case FilterNode::Or: return evalNode(n->a.get(), t) || evalNode(n->b.get(), t);
    case FilterNode::Not: return !evalNode(n->a.get(), t);
    case FilterNode::Text: {
        if (icontains(baseName(t.path), n->value)) return true;
        for (const auto& f : t.fields.list())
            for (const auto& v : f.values)
                if (icontains(v, n->value)) return true;
        return false;
    }
    case FilterNode::Cond: {
        ScriptEnv env;
        env.track = &t;
        std::string v = evalScript(n->operand, env);
        // For multi-value fields every value is tested.
        std::vector<std::string> vals = split(v, kMultiSep);
        const std::string& op = n->op;
        if (op == "PRESENT") return !v.empty();
        if (op == "MISSING") return v.empty();
        for (const auto& x : vals) {
            if (op == "HAS" && icontains(x, n->value)) return true;
            if (op == "IS" && iequals(x, n->value)) return true;
            if (op == "MATCHES" && regexMatch(x, n->value, true)) return true;
            if (op == "GREATER" && !x.empty() && leadingInt(x) > leadingInt(n->value)) return true;
            if (op == "LESS" && !x.empty() && leadingInt(x) < leadingInt(n->value)) return true;
            if (op == "EQUAL" && !x.empty() && leadingInt(x) == leadingInt(n->value)) return true;
        }
        return false;
    }
    }
    return true;
}

}  // namespace

Filter::Filter(const std::string& expr) {
    if (trim(expr).empty()) return;
    FParser p(tokenize(expr));
    root_ = p.parse(error_);
    if (!error_.empty()) root_.reset();
}

bool Filter::matches(const Track& t) const { return evalNode(root_.get(), t); }

}  // namespace at
