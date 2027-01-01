#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace azurerender::ui_editor {

using Key = std::size_t;
constexpr Key none = static_cast<Key>(-1);
using Fields = std::map<std::string, std::string>;

struct Span {
    std::size_t begin{}, end{};
    std::size_t size() const { return end - begin; }
};

struct Attribute {
    Span whole, value;
    char quote{};
    std::string text;
};

struct Element {
    Key parent = none;
    std::vector<Key> children;
    std::string tag;
    std::map<std::string, Attribute> attributes;
    Span start, finish;
    std::size_t insertion{};
    bool closed{};
    std::string get(const std::string& name) const;
    bool container() const;
};

struct Sources {
    std::string rml;
    Fields sheets; // Exact href -> source text, in project assets.
    bool operator==(const Sources& other) const { return rml == other.rml && sheets == other.sheets; }
};

struct PaletteItem {
    const char* kind;
    const char* title;
    const char* tag;
    const char* attributes;
    const char* content; // nullptr for a void element
};

const std::vector<PaletteItem>& palette();

struct Change {
    Fields attributes, styles;
    std::optional<std::string> text;
};

// All offsets refer to source bytes, never to normalized or reprinted XML.
// A mutation returns a new source, which is parsed before it can be published.
class UiDocumentModel {
public:
    explicit UiDocumentModel(Sources sources);
    const Sources& sources() const { return sources_; }
    const Element& at(Key key) const;
    const std::vector<Element>& elements() const { return elements_; }
    const std::vector<Key>& links() const { return links_; }
    Key root() const { return body_; }
    Key find(const std::string& id) const;
    bool editable(Key key) const;
    std::optional<std::string> text(Key key) const;
    Fields inlineStyle(Key key) const;
    Sources patch(Key key, const Change&) const;
    Sources rule(const std::string& href, const std::string& selector, const Fields&) const;
    Sources insert(Key parent, Key before, const std::string& kind) const;
    Sources erase(Key key) const;
    Sources duplicate(Key key) const;
    Sources move(Key key, Key parent, Key before) const;
    std::size_t destination(Key parent, Key before) const;
    static std::string escape(std::string_view text, char quote = 0);
private:
    Sources sources_;
    std::vector<Element> elements_;
    std::vector<Key> links_;
    Key body_ = none;
    void scan();
    std::string place(Key parent, Key before, std::string fragment, Key moving) const;
};
} // namespace azurerender::ui_editor
