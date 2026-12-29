#pragma once

#include "gameplay/ProjectModule.hpp"
#include "runtime/Project.hpp"
#include "runtime/ScriptRuntimeRegistry.hpp"
#include "runtime/SystemRegistry.hpp"

namespace azurerender::application {

// Composition roots may register more runtime systems before constructing a game.
// Applications copy the catalog. Sessions never mutate the process catalog.
SystemRegistry& systemCatalog();
SystemRegistry systems();
nlohmann::json configuration(const Project& project);
std::unique_ptr<GameRuntime> createGame(RuntimeLifecycle& runtime, const Project& project);

ScriptRuntimeRegistry scriptBackends();
std::unique_ptr<IScriptRuntime> scripts(const Project&, RuntimeLifecycle&, GameRuntime&, AssetDatabase&);

} // namespace azurerender::application
