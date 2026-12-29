#pragma once

#include "runtime/PhysicsWorld.hpp"

namespace azurerender {
class RuntimeServiceRegistry;

// Preserve systemContext.physics.step(...) without installing a world for
// every system. Sampling before the first simulation returns a zero velocity.
class PhysicsAccess final {
public:
    PhysicsAccess(RuntimeServiceRegistry& registry) noexcept : registry_(&registry) {}
    PhysicsAccess(PhysicsWorld& external) noexcept : external_(&external) {}
    [[nodiscard]] PhysicsWorld* find() const noexcept;
    PhysicsWorld& get() const;
    std::vector<PhysicsEvent> step(RuntimeLifecycle& runtime, float dt,
                                   const std::map<ecs::Entity, CharacterMotion>& commands) const;
    std::array<float,3> velocity(ecs::Entity entity) const;
    std::array<float,3> actualVelocity(ecs::Entity entity) const;
    std::array<float,3> groundVelocity(ecs::Entity entity) const;

private:
    RuntimeServiceRegistry* registry_ = nullptr;
    PhysicsWorld* external_ = nullptr;
};
} // namespace azurerender
