#include "app/ProjectRuntimeAssembly.hpp"
#include "gameplay/SharedSystems.hpp"
#include "runtime/GameRuntime.hpp"
#include "scripting/lua/LuaScriptingModule.hpp"
#if AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE
#include "scripting/dotnet/ManagedScriptingModule.hpp"
#endif

namespace azurerender::application {

SystemRegistry& systemCatalog() {
    static auto catalog = [] {
        SystemRegistry registry;
        gameplay::registerSharedSystems(registry);
        registerProjectSystems(registry);
        return registry;
    }();
    return catalog;
}

SystemRegistry systems() { return systemCatalog(); }

nlohmann::json configuration(const Project& project) {
    // A missing profile identifies legacy projects. An explicit empty list is authoritative.
    return project.runtimeConfiguration.is_null() ? legacyConfiguration() : project.runtimeConfiguration;
}

std::unique_ptr<GameRuntime> createGame(RuntimeLifecycle& runtime, const Project& project) {
    return std::make_unique<GameRuntime>(runtime, systems(), configuration(project));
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
