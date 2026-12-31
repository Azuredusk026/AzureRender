#include "StyleSheet.hpp"
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/PropertyDictionary.h>
#include <RmlUi/Core/StyleSheetSpecification.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace azurerender::ui_editor::rcss {
namespace {
using View = std::string_view;
struct Declaration { std::string name; Span whole, value; };
struct Rule { std::string selector; Span body; std::vector<Declaration> properties; };

[[noreturn]] void error(std::size_t at, const char* what) {
    throw std::invalid_argument("RCSS byte " + std::to_string(at) + ": " + what);
}

bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool propertyName(View name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_';
    });
}

// Token boundaries ignore punctuation in strings, comments, URL arguments
// and attribute selectors. Retain leading/trailing trivia around every value.
class Reader {
public:
    explicit Reader(View text) : text_(text) {}
    std::vector<Rule> sheet() {
        std::vector<Rule> rules;
        blocks(&rules, 0);
        return rules;
    }
    std::vector<Declaration> properties(bool block = false) {
        std::vector<Declaration> out;
        while (skip() && (!block || current() != '}')) {
            if (current() == ';') { ++pos_; continue; }
            const auto key = token(":;{}");
            if (current() != ':' || !propertyName(view(key))) error(key.begin, "expected property name and ':'");
            ++pos_;
            const auto value = token(";{}");
            if (!value.size() || current() == '{' || (!block && current() == '}'))
                error(value.begin, "invalid property value");
            const auto end = current() == ';' ? ++pos_ : value.end;
            out.push_back({std::string(view(key)), {key.begin, end}, value});
        }
        return out;
    }
    void check(View stops) {
        const auto item = token(stops);
        if (!item.size() || pos_ != text_.size()) error(pos_, "unexpected delimiter");
    }
private:
    View text_;
    std::size_t pos_ = 0;
    char current() const { return pos_ == text_.size() ? 0 : text_[pos_]; }
    View view(Span s) const { return text_.substr(s.begin, s.size()); }
    bool skip() {
        while (pos_ < text_.size()) {
            if (space(current())) { ++pos_; continue; }
            if (text_.substr(pos_, 2) != "/*") return true;
            const auto end = text_.find("*/", pos_ + 2);
            if (end == View::npos) error(pos_, "unterminated comment");
            pos_ = end + 2;
        }
        return false;
    }
    Span token(View stops) {
        skip();
        Span span{pos_, pos_};
        std::string delimiters;
        while (skip()) {
            const char c = current();
            if (delimiters.empty() && stops.find(c) != View::npos) break;
            ++pos_;
            if (c == '"' || c == '\'') {
                while (current() && current() != c) {
                    if (current() == '\\' && pos_ + 1 < text_.size()) ++pos_;
                    ++pos_;
                }
                if (!current()) error(pos_, "unterminated string");
                ++pos_;
            } else if (c == '\\' && pos_ < text_.size()) ++pos_;
            else if (c == '(' || c == '[') delimiters += c == '(' ? ')' : ']';
            else if (c == ')' || c == ']') {
                if (delimiters.empty() || delimiters.back() != c) error(pos_, "unmatched delimiter");
                delimiters.pop_back();
            }
            span.end = pos_;
        }
        if (!delimiters.empty()) error(pos_, "unclosed delimiter");
        return span;
    }
    void blocks(std::vector<Rule>* rules, unsigned depth) {
        if (depth > 64) error(pos_, "nesting limit");
        while (skip() && (!depth || current() != '}')) {
            const auto head = token("{;}");
            const auto selector = view(head);
            if (selector.empty()) error(pos_, "expected selector");
            if (current() == ';' && selector.front() == '@') { ++pos_; continue; }
            if (current() != '{') error(pos_, "expected '{'");
            const auto start = ++pos_;
            if (selector.find("@media") == 0 || selector.find("@keyframes") == 0 ||
                selector.find("@supports") == 0) {
                blocks(nullptr, depth + 1);
            } else {
                auto items = properties(true);
                if (rules) rules->push_back({std::string(selector), {start, pos_}, std::move(items)});
            }
            if (current() != '}') error(pos_, "unclosed rule");
            ++pos_;
        }
    }
};

Fields values(const std::string& source, const std::vector<Declaration>& items) {
    Fields result;
    for (const auto& item : items) result[item.name] = source.substr(item.value.begin, item.value.size());
    return result;
}

std::string edit(std::string source, const std::vector<Declaration>& items, std::size_t end, Fields fields) {
    std::string added;
    for (const auto& [key, value] : fields) {
        if (!propertyName(key)) error(end, "bad property name");
        if (value.empty()) continue;
        Reader(value).check(";{}");
        if (std::none_of(items.begin(), items.end(), [&](const auto& i) { return i.name == key; }))
            added += " " + key + ": " + value + ";";
    }
    if (!added.empty()) {
        if (!items.empty() && source[items.back().whole.end - 1] != ';') added.insert(0, ";");
        source.insert(end, added);
    }
    // Override the last declaration. Clearing a field removes all its fallbacks.
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        const auto found = fields.find(it->name);
        if (found == fields.end()) continue;
        if (found->second.empty()) source.erase(it->whole.begin, it->whole.size());
        else {
            source.replace(it->value.begin, it->value.size(), found->second);
            fields.erase(found);
        }
    }
    return source;
}
} // namespace

void validate(const std::string& source) { Reader(source).sheet(); }
void validateChanges(const Fields& fields) {
    if (fields.empty()) return;
    // Check only the new declarations. Hand-authored extensions can be
    // installed by a game, and their original values must remain untouched.
    const bool own = !Rml::GetSystemInterface();
    if (own && !Rml::Initialise()) throw std::runtime_error("Cannot initialize RCSS property validation");
    struct Scope {
        bool own;
        ~Scope() { if (own) Rml::Shutdown(); }
    } scope{own};
    for (const auto& [key, value] : fields) {
        if (value.empty() || key.find("--") == 0) continue;
        Rml::PropertyDictionary parsed;
        if (!Rml::StyleSheetSpecification::ParsePropertyDeclaration(parsed, key, value))
            throw std::invalid_argument("Invalid RCSS declaration: " + key + " = " + value);
    }
}
Fields declarations(const std::string& source) { return values(source, Reader(source).properties()); }
Fields rule(const std::string& source, const std::string& selector) {
    const auto rules = Reader(source).sheet();
    for (auto it = rules.rbegin(); it != rules.rend(); ++it)
        if (selector == it->selector) return values(source, it->properties);
    return {};
}
std::string patch(const std::string& source, const Fields& fields) {
    return edit(source, Reader(source).properties(), source.size(), fields);
}
std::string patchRule(const std::string& source, const std::string& selector, const Fields& fields) {
    Reader(selector).check(";{}");
    if (selector.front() == '@') error(0, "expected a style selector");
    const auto rules = Reader(source).sheet();
    for (auto it = rules.rbegin(); it != rules.rend(); ++it)
        if (selector == it->selector) return edit(source, it->properties, it->body.end, fields);
    const auto added = patch("", fields);
    if (added.empty()) return source;
    const std::string newline = source.find("\r\n") == std::string::npos ? "\n" : "\r\n";
    return source + newline + selector + " {" + added + " }" + newline;
}
} // namespace azurerender::ui_editor::rcss
