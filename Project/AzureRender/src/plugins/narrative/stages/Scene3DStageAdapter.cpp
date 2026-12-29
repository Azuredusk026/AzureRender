#include "Scene3DStageAdapter.hpp"
#include "ecs/CameraComponents.hpp"
#include "runtime/RuntimeLifecycle.hpp"

#include <cmath>
#include <set>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
template<class T>
T& requireComponent(RuntimeLifecycle& runtime, ecs::EntityHandle handle) {
    auto& world = runtime.world();
    auto* component = world.valid(handle) ? world.tryGet<T>(handle.entity) : nullptr;
    if (!component) throw std::invalid_argument("Stage binding is stale or missing a required component");
    return *component;
}

ecs::TransformComponent transform(const ecs::TransformComponent& rest, const RigPose& delta) {
    auto pose = rest;
    pose.rotation[1] += delta.yaw;
    for (std::size_t i=0; i<3; ++i) {
        pose.translation[i] += delta.offset[i];
        pose.scale[i] *= delta.scale;
        for (const auto v : {pose.translation[i],pose.rotation[i],pose.scale[i]})
            if (!std::isfinite(v) || std::abs(v)>100000)
                throw std::invalid_argument("Stage transform outside ECS range");
    }
    return pose;
}
} // namespace

Scene3DStageAdapter::Scene3DStageAdapter(const nlohmann::json& bindings, RuntimeLifecycle& runtime, Trigger trigger)
    : rig_(bindings),runtime_(runtime),trigger_(std::move(trigger)) {
    for (const auto& [key,id] : rig_.targets()) {
        const auto handle = runtime_.world().handle(runtime_.entity(id));
        targets_.emplace(id,Target{handle,requireComponent<ecs::TransformComponent>(runtime_,handle)});
    }
    std::set<ecs::Entity> distinct;
    for (const auto& [name,value] : rig_.shots()) {
        const auto id = value.get<std::string>();
        const auto handle = runtime_.world().handle(runtime_.entity(id));
        requireComponent<game::GameCamera>(runtime_,handle);
        if (!distinct.insert(handle.entity).second) throw std::invalid_argument("Camera binding repeated: " + id);
        cameras_.emplace(name,handle);
    }
}

void Scene3DStageAdapter::validate(const StageAction& action) const { rig_.validate(action); }

void Scene3DStageAdapter::apply(const StageSample& frame) {
    const auto pose = rig_.sample(frame);
    // Prepare the whole pose before publishing any of its channels.
    std::vector<std::pair<ecs::TransformComponent*,ecs::TransformComponent>> changes;
    for (const auto& [id,target] : targets_) {
        auto& component = requireComponent<ecs::TransformComponent>(runtime_,target.handle);
        const auto found = pose.targets.find(id);
        changes.emplace_back(&component,found == pose.targets.end() ? target.rest
                                                                    : transform(target.rest,found->second));
    }
    std::vector<std::pair<game::GameCamera*,bool>> cameras;
    for (const auto& [name,handle] : cameras_)
        cameras.emplace_back(&requireComponent<game::GameCamera>(runtime_,handle),name == pose.shot);
    for (const auto& [target,value] : changes) *target = value;
    for (const auto& [camera,enabled] : cameras) camera->enabled = enabled;
    activeCamera_ = pose.shot.empty() ? "" : runtime_.nodeId(cameras_.at(pose.shot).entity);
    if (!trigger_ || !frame.activation) return;
    // A parent can stay suspended for arbitrarily many child activations.
    // Only retire frames that have returned or advanced to another line.
    triggers_.erase(triggers_.upper_bound(frame.depth),triggers_.end());
    auto& cursor = triggers_[frame.depth];
    if (cursor.activation != frame.activation) cursor = {frame.activation,0};
    for (const auto& event : pose.triggers) {
        if (event.key < cursor.next) continue;
        trigger_(targets_.at(event.target).handle.entity,event.name);
        cursor.next = event.key+1;
    }
}
} // namespace azurerender::narrative
