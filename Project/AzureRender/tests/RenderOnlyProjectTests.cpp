#include "gameplay/ProjectModule.hpp"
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
    const auto& configuration = application::legacyConfiguration();
    if (configuration != Project::emptyRuntimeConfiguration() || !configuration.at("systems").empty())
        throw std::runtime_error("Render-only projects must start with an empty runtime");

    RuntimeLifecycle runtime;
    runtime.start();
    GameRuntime game(runtime, systems, configuration);
    game.advance(1.0 / 60.0);
    if (game.steps() != 1 || game.hasCamera() || !game.input().keys().empty())
        throw std::runtime_error("Unexpected input or camera after the first step");
    const nlohmann::json initial = {{"frame", 1}};
    auto report = initial;
    application::appendProjectObservations(runtime, report);
    if (report != initial) throw std::runtime_error("Unexpected project observations");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
