#pragma once

#include "runtime/IRuntimeService.hpp"
#include "runtime/PhysicsWorld.hpp"

#include <functional>
#include <memory>
#include <utility>

namespace azurerender {
// Commands are captured before systems run. Contacts are delivered only after
// all systems have completed their fixed step.
class PhysicsService final : public IRuntimeService {
public:
    using Motions = std::map<ecs::Entity, CharacterMotion>;
    using Listener = std::function<void(const PhysicsEvent&)>;

    PhysicsWorld& world() noexcept { return world_; }
    const PhysicsWorld& world() const noexcept { return world_; }
    const Motions& motions() const noexcept { return motions_; }
    void move(ecs::Entity entity, CharacterMotion input) { motions_[entity] = input; }
    void stage(ecs::Entity entity, CharacterMotion input) { motions_.try_emplace(entity, input); }
    void publish(std::vector<PhysicsEvent> events) { events_ = std::move(events); }
    void listen(Listener listener) {
        listener_ = listener ? std::make_shared<Listener>(std::move(listener)) : nullptr;
    }

    void onSceneChanged(RuntimeLifecycle&) override;
    void onStepBegin(RuntimeLifecycle&, double) override { motions_.clear(); }
    void onSystemsBegin(RuntimeLifecycle&) override { events_.clear(); }
    void onStepEnd(RuntimeLifecycle&, double) override;

private:
    PhysicsWorld world_;
    Motions motions_;
    std::vector<PhysicsEvent> events_;
    std::shared_ptr<Listener> listener_;
};
} // namespace azurerender
