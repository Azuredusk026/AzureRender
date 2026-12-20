#pragma once

#include "gameplay/ProjectModule.hpp"
#include "runtime/Project.hpp"
#include "runtime/ScriptRuntimeRegistry.hpp"
#include "runtime/SystemRegistry.hpp"

namespace azurerender::application {

SystemRegistry systems();
nlohmann::json configuration(const Project& project);
std::unique_ptr<GameRuntime> createGame(RuntimeLifecycle& runtime, const Project& project);

ScriptRuntimeRegistry scriptBackends();
std::unique_ptr<IScriptRuntime> scripts(const Project&, RuntimeLifecycle&, GameRuntime&, AssetDatabase&);

} // namespace azurerender::application
