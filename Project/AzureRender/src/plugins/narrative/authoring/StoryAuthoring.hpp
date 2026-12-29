#pragma once
#include "editor/commands/EditRegistry.hpp"

namespace azurerender::story {
using Mutation = std::function<void(EditorSession&, nlohmann::json&, const nlohmann::json&)>;
EditRegistry::Handler authoredEdit(EditorSession&, std::string operation, Mutation);
EditRegistry::Handler authoringHandler(EditorSession&, const std::string& operation);
nlohmann::json& nodeById(nlohmann::json&, const std::string& id);
nlohmann::json lineFieldSchema();
void patchLine(nlohmann::json&, const nlohmann::json&);
void insertRow(nlohmann::json&, const nlohmann::json& placement, nlohmann::json node);
} // namespace azurerender::story
