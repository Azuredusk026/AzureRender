#pragma once
#include "../UiDocumentModel.hpp"
#include <memory>
#include <nlohmann/json.hpp>

namespace Rml { class Element; }

namespace azurerender {
class Project;
namespace ui_editor {

struct Language {
    Fields normal, extended;
};
using Languages = std::map<std::string, Language>;

// A language table is read-only after import. Variants and button states
// belong to the design canvas and never participate in document history.
struct MockBindings {
    std::shared_ptr<const Languages> languages;
    std::string file, language, length = "normal", state = "normal";
    bool enabled = false;

    void configure(const Project& project, const nlohmann::json& args);
    void apply(Rml::Element& element) const;
    const std::string* lookup(const std::string& key) const;
    nlohmann::json describe() const;
};

} // namespace ui_editor
} // namespace azurerender
