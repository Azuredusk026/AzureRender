#include "UiDocumentModel.hpp"
#include "StyleSheet.hpp"
#include <RmlUi/Core/StringUtilities.h>
#include <cctype>
#include <set>
#include <stdexcept>

namespace azurerender::ui_editor {
namespace {
using View = std::string_view;
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
[[noreturn]] void invalid(std::size_t at, const std::string& reason) {
    throw std::invalid_argument("RML byte " + std::to_string(at) + ": " + reason);
}

// Scan start tags independently of the RmlUi DOM. DOM construction expands
// templates and decodes text, so it cannot supply round-trip source ranges.
class Scanner {
public:
    explicit Scanner(const std::string& text) : text_(text) {
        if (text_.substr(0, 3) == "\xef\xbb\xbf") at_ = 3;
    }
    std::size_t pos() const { return at_; }
    bool done() const { return at_ >= text_.size(); }
    char current() const { return done() ? 0 : text_[at_]; }
    bool take(View token) {
        if (text_.substr(at_, token.size()) != token) return false;
        at_ += token.size();
        return true;
    }
    void skip() { while (space(current())) ++at_; }
    std::string name() {
        const auto begin = at_;
        while (std::isalnum(static_cast<unsigned char>(current())) || current() == '-' || current() == '_' ||
               current() == '.' || current() == ':' || static_cast<unsigned char>(current()) >= 128) ++at_;
        if (at_ == begin) invalid(at_, "expected name");
        return std::string(text_.substr(begin, at_ - begin));
    }
    void until(View end, bool consume = true) {
        const auto found = text_.find(end, at_);
        if (found == View::npos) invalid(at_, "missing " + std::string(end));
        at_ = found + (consume ? end.size() : 0);
    }
    void characters() {
        // Binding expressions can include '<' comparisons.
        while (!done() && current() != '<') {
            if (take("{{")) until("}}");
            else ++at_;
        }
    }
    Element start(std::size_t begin, Key parent) {
        Element e;
        e.parent = parent;
        e.tag = name();
        while (true) {
            e.insertion = at_;
            skip();
            if (take(">")) break;
            if (take("/>")) { e.closed = true; break; }
            if (done() || at_ == e.insertion) invalid(at_, "expected attribute separator");
            Attribute a;
            a.whole.begin = at_;
            const auto key = name();
            const auto afterName = at_;
            skip();
            if (take("=")) {
                skip();
                if (current() == '"' || current() == '\'') {
                    a.quote = current();
                    a.value.begin = ++at_;
                    until(View(&a.quote, 1), false);
                    a.value.end = at_++;
                } else {
                    a.value.begin = at_;
                    while (!done() && !space(current()) && current() != '>' &&
                           text_.substr(at_, 2) != "/>") ++at_;
                    if (a.value.begin == at_) invalid(at_, "missing attribute value");
                    a.value.end = at_;
                }
                a.text = Rml::StringUtilities::DecodeRml(std::string(text_.substr(a.value.begin, a.value.size())));
            } else {
                at_ = afterName;
                a.value = {at_, at_}; // RmlUi boolean attribute.
            }
            a.whole.end = at_;
            if (!e.attributes.emplace(key, std::move(a)).second) invalid(at_, "duplicate attribute " + key);
        }
        e.start = {begin, at_};
        e.finish = {at_, at_};
        return e;
    }
private:
    View text_;
    std::size_t at_{};
};
} // namespace

void UiDocumentModel::scan() {
    Scanner input(sources_.rml);
    std::set<std::string> ids;
    std::vector<Key> parents;
    while (!input.done()) {
        input.skip();
        if (input.done()) break;
        const auto at = input.pos();
        if (input.take("<!--")) { input.until("-->"); continue; }
        if (input.take("<?")) { input.until("?>"); continue; }
        if (input.take("<!DOCTYPE")) { input.until(">"); continue; }
        if (input.take("<![CDATA[")) { input.until("]]>"); continue; }
        if (input.take("</")) {
            const auto name = input.name();
            input.skip();
            if (parents.empty() || !input.take(">") || elements_[parents.back()].tag != name)
                invalid(at, "unmatched closing tag " + name);
            auto& e = elements_[parents.back()];
            e.finish = {at, input.pos()};
            if (name == "style") {
                auto css = sources_.rml.substr(e.start.end, at - e.start.end);
                const auto cdata = css.find("<![CDATA[");
                if (cdata != std::string::npos && css.rfind("]]>") != std::string::npos)
                    css = css.substr(cdata + 9, css.rfind("]]>") - cdata - 9);
                rcss::validate(css);
            }
            parents.pop_back();
            continue;
        }
        if (!input.take("<")) {
            if (parents.empty()) invalid(at, "text outside root");
            input.characters();
            continue;
        }
        if (parents.size() >= 256 || elements_.size() >= 65536) invalid(at, "element budget exceeded");
        const auto key = elements_.size();
        auto e = input.start(at, parents.empty() ? none : parents.back());
        if (parents.empty() && (key || (e.tag != "rml" && e.tag != "template")))
            invalid(at, "expected a single rml or template root");
        if (e.tag == "body") {
            if (body_ != none || e.parent != 0) invalid(at, "expected a single body");
            body_ = key;
        }
        const auto id = e.get("id");
        if (!id.empty() && !ids.insert(id).second) invalid(at, "duplicate id " + id);
        if (e.attributes.count("style")) rcss::declarations(e.get("style"));
        if (e.tag == "link") {
            const auto href = e.get("href");
            if (href.size() >= 5 && href.compare(href.size() - 5, 5, ".rcss") == 0) links_.push_back(key);
        }
        if (e.parent != none) elements_[e.parent].children.push_back(key);
        if (!e.closed) {
            parents.push_back(key);
            if (e.tag == "style" || e.tag == "script") input.until("</" + e.tag, false);
        }
        elements_.push_back(std::move(e));
    }
    if (!parents.empty()) invalid(input.pos(), "unclosed " + elements_[parents.back()].tag);
    if (body_ == none) invalid(input.pos(), "missing body");
}
} // namespace azurerender::ui_editor
