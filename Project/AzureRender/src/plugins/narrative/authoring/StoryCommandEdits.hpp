#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
namespace azurerender {
class EditorSession;
class EditRegistry;
namespace narrative { class NarrativeCommandRegistry; }
namespace story {
void bypassNode(nlohmann::json& doc, const nlohmann::json& node, const narrative::NarrativeCommandRegistry&);
void registerCommandEdits(EditRegistry&, EditorSession&);
}
}
