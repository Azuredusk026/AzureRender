#pragma once

#include "ecs/Entity.hpp"
#include "runtime/IRuntimeService.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace azurerender {
class PhysicsWorld;

using InteractionPolicy = std::function<bool(const RuntimeLifecycle&, ecs::Entity, ecs::Entity)>;
struct InteractionTarget {
    ecs::Entity actor = ecs::kInvalidEntity;
    ecs::Entity target = ecs::kInvalidEntity;
    std::string actorNode, node, prompt;
    std::uint64_t revision = 0;
};

class InteractionRuntime final : public IRuntimeService {
public:
    using Listener = std::function<void(const InteractionTarget&)>;
    void listen(Listener listener);
    void trigger() const;
    void onSceneChanged(RuntimeLifecycle&) override { reset(); }
    void setPolicy(InteractionPolicy policy) { policy_ = std::move(policy); reset(); }
    const std::optional<InteractionTarget>& select(RuntimeLifecycle& runtime,
                                                    const PhysicsWorld& physics, ecs::Entity actor) {
        return select(runtime, &physics, actor);
    }
    const std::optional<InteractionTarget>& select(RuntimeLifecycle& runtime,
                                                    const PhysicsWorld* physics, ecs::Entity actor);
    const std::optional<InteractionTarget>& target() const noexcept { return selected_; }
    void reset() noexcept { selected_.reset(); }

private:
    InteractionPolicy policy_;
    std::shared_ptr<Listener> listener_;
    std::optional<InteractionTarget> selected_;
};
} // namespace azurerender
