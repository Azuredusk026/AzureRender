#include "app/ProjectRuntimeAssembly.hpp"
#include "exploration/ExplorationModule.hpp"
#include "gameplay/SharedSystems.hpp"
#include "resources/ResourceLocator.hpp"
#include "runtime/GameRuntime.hpp"
#include "scripting/lua/LuaScriptingModule.hpp"
#if AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE
#include "scripting/dotnet/ManagedScriptingModule.hpp"
#endif

namespace azurerender::application {

void createGameProject(const std::filesystem::path& directory, const std::string& name) {
    Project::createFromTemplate(directory, name, ResourceLocator().publicAsset("gameplay"));
}

SystemRegistry systems() {
    SystemRegistry registry;
    gameplay::registerSharedSystems(registry);
    exploration::registerSystems(registry);
    return registry;
}

nlohmann::json explorationConfiguration() {
    return exploration::legacyConfiguration();
}

nlohmann::json configuration(const Project& project) {
    // A missing profile identifies legacy projects. An explicit empty list is authoritative.
    return project.runtimeConfiguration.is_null() ? exploration::legacyConfiguration()
                                                 : project.runtimeConfiguration;
}

std::unique_ptr<GameRuntime> createGame(RuntimeLifecycle& runtime, const Project& project) {
    return std::make_unique<GameRuntime>(runtime, systems(), configuration(project));
}

void appendProjectObservations(RuntimeLifecycle& runtime, nlohmann::json& report) {
    exploration::appendObservations(runtime, report);
}

ScriptRuntimeRegistry scriptBackends() {
    ScriptRuntimeRegistry registry;
    registerLuaScripting(registry);
#if AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE
    registerManagedScripting(registry);
#endif
    return registry;
}

std::unique_ptr<IScriptRuntime> scripts(const Project& project, RuntimeLifecycle& runtime,
                                        GameRuntime& game, AssetDatabase& assets) {
    return scriptBackends().create(project.scriptingConfiguration, runtime, game, assets);
}

} // namespace azurerender::application
