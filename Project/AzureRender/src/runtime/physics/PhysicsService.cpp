#include "runtime/physics/PhysicsAccess.hpp"
#include "runtime/physics/PhysicsService.hpp"
#include "runtime/RuntimeServiceRegistry.hpp"

namespace azurerender {
void PhysicsService::onSceneChanged(RuntimeLifecycle& runtime) {
    motions_.clear();
    events_.clear();
    world_.discardPreviousScene(runtime);
}

void PhysicsService::onStepEnd(RuntimeLifecycle&, double) {
    if (!listener_ || events_.empty()) return;
    // A callback can change the listener or publish the next batch.
    auto events = std::move(events_);
    for (const auto& event : events) {
        if (!listener_) break;
        auto notify = listener_;
        (*notify)(event);
    }
}

PhysicsWorld* PhysicsAccess::find() const noexcept {
    if (external_) return external_;
    auto* service = registry_->find<PhysicsService>();
    return service ? &service->world() : nullptr;
}

PhysicsWorld& PhysicsAccess::get() const {
    return external_ ? *external_ : registry_->ensure<PhysicsService>().world();
}

std::vector<PhysicsEvent> PhysicsAccess::step(RuntimeLifecycle& runtime, float dt,
                                               const PhysicsService::Motions& commands) const {
    return get().step(runtime, dt, commands);
}

std::array<float,3> PhysicsAccess::velocity(ecs::Entity entity) const {
    const auto* world = find();
    return world ? world->velocity(entity) : std::array<float,3>{};
}

std::array<float,3> PhysicsAccess::actualVelocity(ecs::Entity entity) const {
    const auto* world = find();
    return world ? world->actualVelocity(entity) : std::array<float,3>{};
}

std::array<float,3> PhysicsAccess::groundVelocity(ecs::Entity entity) const {
    const auto* world = find();
    return world ? world->groundVelocity(entity) : std::array<float,3>{};
}
} // namespace azurerender
