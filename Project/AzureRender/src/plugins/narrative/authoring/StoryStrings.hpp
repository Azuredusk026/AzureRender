#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender {
class EditorContext;
namespace story {
// Diagnostic keys and translator handoffs use the same source identifiers.
nlohmann::json stringTable(const nlohmann::json& document);

// Only writes fresh files under Translations. The optional locale selects
// an existing translation to carry forward in a chapter-based handoff.
nlohmann::json exportStrings(const EditorContext&, const nlohmann::json& document,
                             bool byChapter, const std::string& locale);
} // namespace story
} // namespace azurerender
