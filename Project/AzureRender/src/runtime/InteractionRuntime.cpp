#include "runtime/InteractionRuntime.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/PhysicsWorld.hpp"

#include <cmath>
#include <limits>

namespace azurerender {
void InteractionRuntime::listen(Listener listener) {
    listener_ = listener ? std::make_shared<Listener>(std::move(listener)) : nullptr;
}

void InteractionRuntime::trigger() const {
    if (!selected_ || !listener_) return;
    // A handler may replace its subscription or reset the current selection.
    auto notify = listener_;
    const auto selection = *selected_;
    (*notify)(selection);
}

const std::optional<InteractionTarget>& InteractionRuntime::select(
        RuntimeLifecycle& runtime, const PhysicsWorld* physics, ecs::Entity actor) {
    selected_.reset();
    const auto* origin = runtime.world().tryGet<ecs::TransformComponent>(actor);
    const auto actorNode = runtime.nodeId(actor);
    if (!origin || actorNode.empty()) return selected_;
    float nearest = std::numeric_limits<float>::max();
    auto eye = origin->translation;
    eye[1] += 1;
    runtime.world().each<ecs::TransformComponent, game::Interactable>(
        [&](auto target, const auto& transform, const auto& settings) {
            if (!settings.enabled || target == actor) return;
            const auto node = runtime.nodeId(target);
            if (node.empty() || (policy_ && !policy_(runtime, actor, target))) return;
            std::array<float, 3> delta{};
            float distance = 0;
            for (unsigned axis = 0; axis < 3; ++axis) {
                const float d = transform.translation[axis] - origin->translation[axis];
                distance += d * d;
                delta[axis] = transform.translation[axis] + settings.offset[axis] - eye[axis];
            }
            if (distance > settings.range * settings.range) return;
            if (selected_ && (distance > nearest + 1e-5F ||
                (std::abs(distance - nearest) <= 1e-5F && node >= selected_->node))) return;
            if (physics) {
                const auto hit = physics->sphereSweep(eye, delta, .01F, actor);
                if (hit && hit->entity != target && hit->fraction < .999F) return;
            }
            nearest = distance;
            selected_ = InteractionTarget{actor, target, actorNode, node, settings.prompt, runtime.sceneRevision()};
        });
    return selected_;
}
} // namespace azurerender
