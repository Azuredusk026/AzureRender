#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
namespace azurerender {
class EditorSession;
class EditRegistry;
namespace narrative { class NarrativeCommandRegistry; }
namespace story {
void checkNewRoute(const nlohmann::json& doc, const std::string& from, const nlohmann::json& edge);
std::string routeProblem(const nlohmann::json& doc, const nlohmann::json& request,
                         const narrative::NarrativeCommandRegistry& catalog, bool extendEnding = false);
void bypassNode(nlohmann::json& doc, const nlohmann::json& node, const narrative::NarrativeCommandRegistry&);
void registerCommandEdits(EditRegistry&, EditorSession&);
void registerGraphEdits(EditRegistry&, EditorSession&);
}
}
