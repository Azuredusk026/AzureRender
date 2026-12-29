#include "gameplay/ProjectModule.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/Project.hpp"
#include "runtime/SystemRegistry.hpp"

#include <iostream>
#include <stdexcept>

using namespace azurerender;

int main() try {
    SystemRegistry systems;
    application::registerProjectSystems(systems);
    if (!systems.ids().empty()) throw std::runtime_error("Unexpected project system");
    const auto& types = runtimeComponentRegistry().metadata().types();
    if (!types.count("azure.interactable")) throw std::runtime_error("Shared interaction metadata missing");
    for (const auto* id : {"azure.collectible", "azure.door", "azure.checkpoint", "azure.task-state"})
        if (types.count(id)) throw std::runtime_error(std::string("Unexpected project component: ") + id);
    const auto& configuration = application::legacyConfiguration();
    if (configuration != Project::emptyRuntimeConfiguration() || !configuration.at("systems").empty())
        throw std::runtime_error("Render-only projects must start with an empty runtime");

    RuntimeLifecycle runtime;
    runtime.start();
    GameRuntime game(runtime, systems, configuration);
    game.advance(1.0 / 60.0);
    if (game.steps() != 1 || game.hasCamera() || !game.input().keys().empty())
        throw std::runtime_error("Unexpected input or camera after the first step");
    if (game.services().size() != 0)
        throw std::runtime_error("An empty render session installed optional services");
    if (game.renderCamera().view || game.services().size() != 0)
        throw std::runtime_error("Camera selection installed a controller on an empty scene");
    const nlohmann::json initial = {{"frame", 1}};
    auto report = initial;
    application::appendProjectObservations(runtime, report);
    if (report != initial) throw std::runtime_error("Unexpected project observations");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
