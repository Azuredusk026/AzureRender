#include "ExplorationModule.hpp"
#include "ExplorationDefaults.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"

#include <utility>

namespace azurerender::exploration {
namespace {

class ExplorationPolicy final : public IRuntimeSystem {
public:
    void initialize(RuntimeSystemContext& context) override {
        context.game.setInteractionPolicy([](const RuntimeLifecycle& runtime, ecs::Entity, ecs::Entity target) {
            const auto* item = runtime.world().tryGet<game::Collectible>(target);
            const auto* door = runtime.world().tryGet<game::Door>(target);
            return (!item || !item->collected) && (!door || !door->open);
        });
    }

    void fixedStep(RuntimeSystemContext&) override {}

    void shutdown(RuntimeSystemContext& context) noexcept override {
        context.game.setInteractionPolicy({});
    }
};

} // namespace

void registerSystems(SystemRegistry& registry) {
    registry.add("exploration-policy", [](const nlohmann::json& config) {
        gameplay::fields(config, {});
        return std::make_unique<ExplorationPolicy>();
    });
}

const nlohmann::json& legacyConfiguration() {
    static const auto profile = nlohmann::json::parse(kLegacyRuntime);
    return profile;
}

void appendObservations(RuntimeLifecycle& runtime, nlohmann::json& report) {
    // Platformer replays share the task fields but use their own interaction rules.
    auto& world = runtime.world();
    auto tasks = nlohmann::json::array();
    world.each<game::TaskState>([&](auto entity, const auto& task) {
        tasks.push_back({{"node", runtime.nodeId(entity)}, {"started", task.started},
                         {"collected", task.collected}, {"doorOpened", task.doorOpened},
                         {"completed", task.completed}});
    });

    unsigned remaining = 0;
    bool doorOpen = false;
    bool checkpointActivated = false;
    world.each<game::Collectible>([&](auto, const auto& item) {
        if (!item.collected) ++remaining;
    });
    world.each<game::Door>([&](auto, const auto& door) { doorOpen |= door.open; });
    world.each<game::Checkpoint>([&](auto, const auto& point) { checkpointActivated |= point.activated; });
    report["tasks"] = std::move(tasks);
    report["collectibles"] = remaining;
    report["doorOpen"] = doorOpen;
    report["checkpointActivated"] = checkpointActivated;
}

} // namespace azurerender::exploration
