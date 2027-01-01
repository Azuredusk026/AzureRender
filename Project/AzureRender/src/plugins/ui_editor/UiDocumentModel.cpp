#include "UiDocumentModel.hpp"
#include "StyleSheet.hpp"

#include <RmlUi/Core/StringUtilities.h>
#include <algorithm>
#include <set>
#include <stdexcept>

namespace azurerender::ui_editor {
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::invalid_argument(message); }
bool safeBinding(const std::string& key) {
    return key == "id" || key == "class" || key == "src" || key == "rect" || key == "sprite" ||
           key == "type" || key == "value" || key == "placeholder" || key == "title" ||
           key == "data-action" || key == "data-bind" || key == "data-ui-anchor" || key == "disabled";
}
void validSource(const std::string& source) {
    check(source.size() <= (8u << 20) && source.find('\0') == std::string::npos, "Invalid UI source size or NUL");
}
} // namespace

const std::vector<PaletteItem>& palette() {
    static const std::vector<PaletteItem> items{
        {"div", "Container", "div", "style=\"display: block; position: relative; width: 240px; height: 120px; background-color: #27304b;\"", ""},
        {"text", "Text", "span", "style=\"display: block; color: #ffffff;\"", "Text"},
        {"image", "Image", "img", "style=\"display: inline-block; width: 96px; height: 96px; background-color: #68739c;\"", nullptr},
        {"nine-slice", "Nine-slice", "div", "style=\"display: block; width: 200px; height: 80px; border: 4px #97aafa; background-color: #252d46;\"", ""},
        {"button", "Button", "button", "style=\"display: inline-block; padding: 8px 16px; background-color: #485eac;\"", "Button"},
        {"input", "Input", "input", "type=\"text\" placeholder=\"Input\" style=\"display: inline-block; width: 180px; height: 28px; background-color: #212940;\"", nullptr},
        {"scroll", "Scroll list", "div", "style=\"display: block; position: relative; width: 220px; height: 100px; overflow-y: auto;\"",
            "<div style=\"display: block;\">Item 1</div><div style=\"display: block;\">Item 2</div>"}
    };
    return items;
}

std::string Element::get(const std::string& name) const {
    const auto it = attributes.find(name);
    return it == attributes.end() ? std::string{} : it->second.text;
}
bool Element::container() const {
    return tag != "img" && tag != "input" && tag != "br" && tag != "hr" && tag != "link" &&
           tag != "meta" && tag != "style" && tag != "script";
}

UiDocumentModel::UiDocumentModel(Sources sources) : sources_(std::move(sources)) {
    validSource(sources_.rml);
    scan();
    for (const auto& [href, sheet] : sources_.sheets) {
        validSource(sheet);
        rcss::validate(sheet);
    }
}

const Element& UiDocumentModel::at(Key key) const {
    check(key < elements_.size(), "Unknown element");
    return elements_[key];
}
bool UiDocumentModel::editable(Key key) const {
    while (key < elements_.size() && key != body_) key = elements_[key].parent;
    return key == body_;
}
Key UiDocumentModel::find(const std::string& id) const {
    if (!id.empty()) for (Key key = body_; key < elements_.size(); ++key)
        if (elements_[key].get("id") == id && editable(key)) return key;
    return none;
}
std::optional<std::string> UiDocumentModel::text(Key key) const {
    const auto& e = at(key);
    if (e.closed || !e.children.empty() || !e.container()) return {};
    auto content = sources_.rml.substr(e.start.end, e.finish.begin - e.start.end);
    if (content.find('<') != std::string::npos) return {}; // Mixed content stays byte-exact.
    return Rml::StringUtilities::DecodeRml(content);
}
Fields UiDocumentModel::inlineStyle(Key key) const { return rcss::declarations(at(key).get("style")); }

std::string UiDocumentModel::escape(std::string_view text, char quote) {
    std::string out;
    for (const auto ch : text) {
        if (ch == '&') out += "&amp;";
        else if (ch == '<') out += "&lt;";
        else if (ch == '>') out += "&gt;";
        else if (quote && ch == quote) out += quote == '"' ? "&quot;" : "&#39;";
        else out += ch;
    }
    return out;
}

Sources UiDocumentModel::patch(Key key, const Change& change) const {
    check(editable(key), "Select an element in body");
    const auto& e = at(key);
    auto next = sources_;
    if (change.text) {
        check(text(key).has_value(), "Text replacement needs a plain text leaf");
        next.rml.replace(e.start.end, e.finish.begin - e.start.end, escape(*change.text));
    }
    auto fields = change.attributes;
    for (const auto& [name, value] : fields) {
        check(safeBinding(name), "Unsupported UI attribute");
        if (name == "id") check(value.find_first_of(" \t\r\n") == std::string::npos, "Whitespace in id");
    }
    if (!change.styles.empty()) fields["style"] = rcss::patch(e.get("style"), change.styles);
    std::string added;
    std::map<std::size_t, std::pair<std::size_t, std::string>, std::greater<>> edits;
    for (const auto& [name, value] : fields) {
        const auto it = e.attributes.find(name);
        if (it == e.attributes.end()) {
            if (!value.empty()) added += " " + name + "=\"" + escape(value, '"') + "\"";
            continue;
        }
        const auto& a = it->second;
        if (value.empty()) edits[a.whole.begin] = {a.whole.size(), ""};
        else if (value != a.text && a.quote)
            edits[a.value.begin] = {a.value.size(), escape(value, a.quote)};
        else if (value != a.text)
            edits[a.whole.begin] = {a.whole.size(), name + "=\"" + escape(value, '"') + "\""};
    }
    next.rml.insert(e.insertion, added);
    for (const auto& [at, edit] : edits) next.rml.replace(at, edit.first, edit.second);
    return next;
}
Sources UiDocumentModel::rule(const std::string& href, const std::string& selector, const Fields& fields) const {
    auto next = sources_;
    auto& css = next.sheets.at(href);
    css = rcss::patchRule(css, selector, fields);
    return next;
}

std::size_t UiDocumentModel::destination(Key parent, Key before) const {
    const auto& p = at(parent);
    check(editable(parent) && p.container(), "Target cannot contain elements");
    if (before == none) return p.closed ? p.start.end - 2 : p.finish.begin;
    check(at(before).parent == parent, "Insertion point is not a child of the destination");
    return at(before).start.begin;
}
std::string UiDocumentModel::place(Key parent, Key before, std::string fragment, Key moving) const {
    auto pos = destination(parent, before);
    auto result = sources_.rml;
    if (moving != none) {
        check(moving != body_ && editable(moving) && moving != before, "Invalid move");
        for (auto ancestor = parent; ancestor != none; ancestor = at(ancestor).parent)
            check(ancestor != moving, "Cannot move a parent into its subtree");
        const auto& old = at(moving);
        const auto length = old.finish.end - old.start.begin;
        fragment = result.substr(old.start.begin, length);
        result.erase(old.start.begin, length);
        if (pos >= old.finish.end) pos -= length;
    }
    const auto& target = at(parent);
    if (target.closed) result.replace(pos, 2, ">" + fragment + "</" + target.tag + ">");
    else result.insert(pos, fragment);
    return result;
}
Sources UiDocumentModel::insert(Key parent, Key before, const std::string& kind) const {
    const auto& items = palette();
    const auto item = std::find_if(items.begin(), items.end(), [&](const auto& i) { return i.kind == kind; });
    check(item != items.end(), "Unknown palette item");
    std::string id;
    unsigned suffix = 0;
    do { id = kind + "-" + std::to_string(++suffix); } while (find(id) != none);
    const std::string tag = item->tag;
    std::string rml = "<" + tag + " id=\"" + id + "\" " + item->attributes;
    rml += item->content ? std::string(">") + item->content + "</" + tag + ">" : " />";
    return {place(parent, before, std::move(rml), none), sources_.sheets};
}
Sources UiDocumentModel::erase(Key key) const {
    check(editable(key) && key != body_, "Cannot remove the document root");
    const auto& e = at(key);
    auto next = sources_;
    next.rml.erase(e.start.begin, e.finish.end - e.start.begin);
    return next;
}
Sources UiDocumentModel::duplicate(Key key) const {
    check(editable(key) && key != body_, "Cannot duplicate the document root");
    const auto& source = at(key);
    std::set<std::string> used;
    for (const auto& e : elements_)
        if (auto id = e.get("id"); !id.empty()) used.insert(std::move(id));
    // The parser stores a subtree contiguously in source order. Rewrite only IDs and
    // local label targets. Whitespace, mixed content and application bindings stay intact.
    std::map<std::string, std::string> ids;
    Key end = key;
    for (; end < elements_.size() && at(end).start.begin < source.finish.end; ++end) {
        const auto id = at(end).get("id");
        if (id.empty()) continue;
        auto copy = id + "-copy";
        for (unsigned i = 2; !used.insert(copy).second; ++i) copy = id + "-copy-" + std::to_string(i);
        ids.emplace(id, std::move(copy));
    }
    std::map<std::size_t, std::pair<Span, std::string>> replacements;
    for (auto i = key; i < end; ++i) {
        for (const auto& [name, attr] : at(i).attributes) {
            if (name != "id" && name != "for") continue;
            const auto found = ids.find(attr.text);
            if (found == ids.end()) continue;
            auto value = escape(found->second, attr.quote ? attr.quote : '"');
            if (!attr.quote) value = "\"" + value + "\"";
            replacements.emplace(attr.value.begin, std::make_pair(attr.value, std::move(value)));
        }
    }
    std::string fragment;
    auto start = source.start.begin;
    for (const auto& [pos, replacement] : replacements) {
        fragment.append(sources_.rml, start, pos - start);
        fragment += replacement.second;
        start = replacement.first.end;
    }
    fragment.append(sources_.rml, start, source.finish.end - start);
    auto next = sources_;
    next.rml.insert(source.finish.end, fragment);
    return next;
}
Sources UiDocumentModel::move(Key key, Key parent, Key before) const {
    return {place(parent, before, {}, key), sources_.sheets};
}
} // namespace azurerender::ui_editor
