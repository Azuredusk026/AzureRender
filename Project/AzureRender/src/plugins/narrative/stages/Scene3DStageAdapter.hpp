#pragma once

#include "StageRig.hpp"
#include "ecs/Components.hpp"
#include "ecs/World.hpp"
#include <functional>

namespace azurerender {
class RuntimeLifecycle;

namespace narrative {

// Only explicitly bound ECS entities are writable. The adapter never writes
// the authored level or changes scenes. Unbound gameplay keeps its own poses.
class Scene3DStageAdapter final : public IStageAdapter {
public:
    using Trigger = std::function<void(ecs::Entity,const std::string&)>;
    Scene3DStageAdapter(const nlohmann::json& bindings, RuntimeLifecycle& runtime, Trigger trigger = {});
    void validate(const StageAction&) const override;
    void apply(const StageSample&) override;
    const auto& activeCamera() const noexcept { return activeCamera_; }
private:
    struct Target {
        ecs::EntityHandle handle;
        ecs::TransformComponent rest;
    };
    StageRig rig_;
    RuntimeLifecycle& runtime_;
    Trigger trigger_;
    std::map<std::string,Target> targets_;
    std::map<std::string,ecs::EntityHandle> cameras_;
    std::map<std::uint64_t,std::size_t> consumed_;
    std::string activeCamera_;
};

} // namespace narrative
} // namespace azurerender
