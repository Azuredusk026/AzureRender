#pragma once

#include "ecs/Entity.hpp"
#include "animation/InertializationRequest.hpp"
#include "render/LinearMath.hpp"
#include <memory>
#include <optional>
#include <string>
#include <nlohmann/json_fwd.hpp>

struct LoadedAsset;
class PreparedAssetAnimations;
namespace azurerender {
class RuntimeLifecycle;
class PhysicsWorld;
struct NodeAnimationFrame;
struct RuntimeFootPlant;
class LookAt;
class LayerPathCache;
class RuntimeSpringBones;
class PoseInertializer;
class GraphLayerHistory;

class PosePostProcessStack {
public:
    explicit PosePostProcessStack(const nlohmann::json& graph, std::optional<std::uint32_t> idleClip = {});
    ~PosePostProcessStack();

    bool active() const;
    bool boundTo(const std::shared_ptr<const LoadedAsset>& mesh) const noexcept { return mesh_ == mesh; }
    std::string targetNode() const;
    void bind(const std::string& path, std::shared_ptr<const LoadedAsset> mesh,
              std::shared_ptr<const PreparedAssetAnimations> animations);
    void advanceHiddenLayers(const NodeAnimationFrame& frame, InertializationRequest inertia, double delta);
    void evaluate(NodeAnimationFrame& frame, const internal::Matrix4& model, const RuntimeLifecycle& runtime,
                  const PhysicsWorld& physics, ecs::Entity entity, double delta, bool observe,
                  const std::optional<internal::Vector3>& targetWorld = {},
                  InertializationRequest inertia = {});
    nlohmann::json footPlantObservation() const;
    nlohmann::json lookAtObservation() const;
    nlohmann::json springBoneObservation() const;

private:
    std::shared_ptr<RuntimeFootPlant> feet_;
    std::unique_ptr<LookAt> lookAt_;
    std::unique_ptr<LayerPathCache> layerPaths_;
    std::unique_ptr<RuntimeSpringBones> springs_;
    std::unique_ptr<PoseInertializer> history_;
    std::unique_ptr<GraphLayerHistory> layerHistory_;
    std::shared_ptr<const LoadedAsset> mesh_;
    std::shared_ptr<const PreparedAssetAnimations> samples_;
    std::optional<std::uint32_t> idle_;
    bool reuseSampledPose_ = false;
};

} // namespace azurerender
