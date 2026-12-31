#include "MockBindings.hpp"
#include "../UiFiles.hpp"
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/StringUtilities.h>
#include <stdexcept>

namespace azurerender::ui_editor {
namespace {
using Json = nlohmann::json;
Fields readFields(const Json& table) {
    if (!table.is_object() || table.size() > 4096)
        throw std::invalid_argument("Expected a map of binding keys to text");
    Fields result;
    for (const auto& [key, raw] : table.items()) {
        if (key.empty() || key.size() > 256 || !raw.is_string())
            throw std::invalid_argument("Invalid binding key or text");
        auto text = raw.get<std::string>();
        if (text.size() > 65536 || text.find('\0') != text.npos)
            throw std::invalid_argument("Invalid sample text: " + key);
        result.emplace(key, std::move(text));
    }
    return result;
}

std::shared_ptr<const Languages> load(const Project& project, const std::string& file) {
    const auto table = Json::parse(readSource(projectFile(project, file, ".json")));
    if (!table.is_object() || !table.contains("schemaVersion") || !table.at("schemaVersion").is_number_integer()
            || table.at("schemaVersion") != 1 || !table.contains("languages"))
        throw std::invalid_argument("Expected schemaVersion 1 and languages in binding JSON");
    const auto& langs = table.at("languages");
    if (!langs.is_object() || langs.empty() || langs.size() > 64)
        throw std::invalid_argument("Expected 1 to 64 preview languages");
    auto result = std::make_shared<Languages>();
    for (const auto& [locale, row] : langs.items()) {
        if (locale.empty() || locale.size() > 48 || locale.find_first_of("#\r\n") != locale.npos ||
            !row.is_object() || !row.contains("normal"))
            throw std::invalid_argument("Expected a language name and normal text");
        auto& sample = (*result)[locale];
        sample.normal = readFields(row.at("normal"));
        if (row.contains("long")) sample.extended = readFields(row.at("long"));
    }
    return result;
}
} // namespace

void MockBindings::configure(const Project& project, const Json& args) {
    auto candidate = *this;
    if (args.contains("file")) {
        candidate.file = args.at("file").get<std::string>();
        if (candidate.file.empty()) { *this = MockBindings{}; return; }
        candidate.languages = load(project, candidate.file);
        if (!candidate.languages->count(candidate.language))
            candidate.language = candidate.languages->begin()->first;
    }
    candidate.enabled = args.value("enabled", true);
    candidate.language = args.value("language", candidate.language);
    candidate.length = args.value("length", candidate.length);
    candidate.state = args.value("state", candidate.state);
    if (candidate.length != "normal" && candidate.length != "long")
        throw std::invalid_argument("Unknown text length");
    if (candidate.state != "normal" && candidate.state != "hover" &&
        candidate.state != "active" && candidate.state != "disabled")
        throw std::invalid_argument("Unknown button state");
    if (candidate.languages ? !candidate.languages->count(candidate.language) : !candidate.language.empty())
        throw std::invalid_argument("Unknown preview language");
    *this = std::move(candidate);
}

const std::string* MockBindings::lookup(const std::string& key) const {
    if (!enabled || !languages || key.empty()) return nullptr;
    const auto& row = languages->at(language);
    if (length == "long") {
        auto it = row.extended.find(key);
        if (it != row.extended.end()) return &it->second;
    }
    auto it = row.normal.find(key);
    return it == row.normal.end() ? nullptr : &it->second;
}

void MockBindings::apply(Rml::Element& element) const {
    if (!enabled) return;
    const auto& tag = element.GetTagName();
    const bool input = tag == "input";
    const auto type = element.GetAttribute<Rml::String>("type", "");
    if (tag == "button" || element.HasAttribute("data-action") ||
        (input && (type == "button" || type == "submit"))) {
        if (state == "disabled") element.SetAttribute("disabled", true);
        else element.RemoveAttribute("disabled");
        element.SetPseudoClass("disabled", state == "disabled");
        element.SetPseudoClass("hover", state == "hover" || state == "active");
        element.SetPseudoClass("active", state == "active");
    }
    const auto key = element.GetAttribute<Rml::String>("data-bind",
        element.GetAttribute<Rml::String>("data-initial-text", element.GetId()));
    const auto* value = lookup(key);
    if (value && (input || tag == "textarea")) element.SetAttribute("value", *value);
    else if (value && tag != "img" && tag != "body") {
        bool textOnly = true;
        for (int i = 0; i < element.GetNumChildren(); ++i)
            if (!dynamic_cast<Rml::ElementText*>(element.GetChild(i))) { textOnly = false; break; }
        if (textOnly) element.SetInnerRML(Rml::StringUtilities::EncodeRml(*value));
    }
    for (int i = 0; i < element.GetNumChildren(); ++i) {
        auto& child = *element.GetChild(i);
        if (!dynamic_cast<Rml::ElementText*>(&child)) apply(child);
    }
}

Json MockBindings::describe() const {
    auto names = Json::array();
    if (languages) for (const auto& entry : *languages) names.push_back(entry.first);
    return {{"enabled", enabled}, {"file", file}, {"language", language}, {"languages", names},
            {"length", length}, {"state", state}};
}
} // namespace azurerender::ui_editor
