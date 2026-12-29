#include "ExplorationComponents.hpp"
#include "ExplorationBindings.hpp"
#include "ExplorationDefaults.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "gameplay/ProjectModule.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "resources/ResourceLocator.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/Project.hpp"

#include <mutex>
#include <utility>

namespace azurerender::application {
namespace {

void installComponents() {
    auto& registry = runtimeComponentRegistry();
    reflection::installExplorationComponents(registry);
    registry.setPresentation("azure.collectible", {"收集物", "应用行为"});
    registry.setPresentation("azure.door", {"门状态", "应用行为"});
    registry.setPresentation("azure.checkpoint", {"检查点", "应用行为"});
    registry.setPresentation("azure.task-state", {"任务状态", "应用行为"});
}

class ExplorationPolicy final : public IRuntimeSystem {
public:
    void initialize(RuntimeSystemContext& context) override {
        context.game.setInteractionPolicy([](const RuntimeLifecycle& runtime, ecs::Entity, ecs::Entity target) {
            const auto* item = runtime.world().tryGet<exploration::Collectible>(target);
            const auto* door = runtime.world().tryGet<exploration::Door>(target);
            return (!item || !item->collected) && (!door || !door->open);
        });
    }

    void fixedStep(RuntimeSystemContext&) override {}

    void shutdown(RuntimeSystemContext& context) noexcept override {
        context.game.setInteractionPolicy({});
    }
};

} // namespace

void createGameProject(const std::filesystem::path& directory, const std::string& name) {
    Project::createFromTemplate(directory, name, ResourceLocator().publicAsset("gameplay"));
}

void registerProjectSystems(SystemRegistry& registry) {
    static std::once_flag components;
    std::call_once(components, installComponents);
    registry.add("exploration-policy", [](const nlohmann::json& config) {
        gameplay::fields(config, {});
        return std::make_unique<ExplorationPolicy>();
    });
}

const nlohmann::json& legacyConfiguration() {
    static const auto profile = nlohmann::json::parse(exploration::kLegacyRuntime);
    return profile;
}

void appendProjectObservations(RuntimeLifecycle& runtime, nlohmann::json& report) {
    // Platformer replays share the task fields but use their own interaction rules.
    auto& world = runtime.world();
    auto tasks = nlohmann::json::array();
    world.each<exploration::TaskState>([&](auto entity, const auto& task) {
        tasks.push_back({{"node", runtime.nodeId(entity)}, {"started", task.started},
                         {"collected", task.collected}, {"doorOpened", task.doorOpened},
                         {"completed", task.completed}});
    });

    unsigned remaining = 0;
    bool doorOpen = false;
    bool checkpointActivated = false;
    world.each<exploration::Collectible>([&](auto, const auto& item) {
        if (!item.collected) ++remaining;
    });
    world.each<exploration::Door>([&](auto, const auto& door) { doorOpen |= door.open; });
    world.each<exploration::Checkpoint>([&](auto, const auto& point) { checkpointActivated |= point.activated; });
    report["tasks"] = std::move(tasks);
    report["collectibles"] = remaining;
    report["doorOpen"] = doorOpen;
    report["checkpointActivated"] = checkpointActivated;
}

} // namespace azurerender::application
