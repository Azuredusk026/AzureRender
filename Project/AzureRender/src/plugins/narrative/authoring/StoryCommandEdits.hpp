#pragma once
#include <nlohmann/json_fwd.hpp>
#include <string>
namespace azurerender {
class EditorSession;
class EditRegistry;
namespace story {
void bypassCommand(nlohmann::json& doc, const nlohmann::json& node);
void registerCommandEdits(EditRegistry&, EditorSession&);
}
}
