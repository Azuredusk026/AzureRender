#pragma once

#include "runtime/Project.hpp"
#include "runtime/ScriptRuntimeRegistry.hpp"
#include "runtime/SystemRegistry.hpp"

namespace azurerender::application {

void createGameProject(const std::filesystem::path& directory, const std::string& name);
SystemRegistry systems();
nlohmann::json explorationConfiguration();
nlohmann::json configuration(const Project& project);
std::unique_ptr<GameRuntime> createGame(RuntimeLifecycle& runtime, const Project& project);
void appendProjectObservations(RuntimeLifecycle& runtime, nlohmann::json& report);

ScriptRuntimeRegistry scriptBackends();
std::unique_ptr<IScriptRuntime> scripts(const Project&, RuntimeLifecycle&, GameRuntime&, AssetDatabase&);

} // namespace azurerender::application
