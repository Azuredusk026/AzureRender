#pragma once

#include "animation/FootPlant.hpp"
#include "animation/MaskedAnimation.hpp"
#include "animation/ExpressionPose.hpp"
#include <set>

namespace azurerender {

// Solve in parent space so a scaled parent does not skew the target direction.
inline float aimBone(const LoadedAsset& asset, AssetPose& pose, std::size_t index,
                     const Vector3& localForward, const Vector3& targetModel,
                     float maxAngleDegrees, float weight) {
    using namespace internal;
    const auto& node = asset.nodes.at(index);
    auto& local = pose.local.at(index);
    const auto& world = pose.nodeWorldMatrices.at(index);
    const auto parentSpace = [&](Vector3 value) {
        return node.parent < 0 ? value : foot_plant::untransformVector(pose.nodeWorldMatrices[node.parent],value);
    };
    const auto direction = parentSpace(subtract(targetModel,foot_plant::origin(world)));
    const auto forward = parentSpace(subtract(transformPosition(world,localForward),foot_plant::origin(world)));
    if (vectorLength(direction) < 1e-6F || vectorLength(forward) < 1e-6F || weight == 0) return 0;
    const auto delta = foot_plant::between(forward,direction);
    const Vector3 axis{delta[0],delta[1],delta[2]};
    const float sine = vectorLength(axis);
    if (sine < 1e-7F) return 0;
    constexpr float radians = .01745329252F;
    const float angle = weight * std::min(maxAngleDegrees*radians,2.F*std::atan2(sine,delta[3]));
    const auto xyz = scaleVector(axis,std::sin(angle*.5F)/sine);
    local.rotation = foot_plant::multiply({xyz[0],xyz[1],xyz[2],std::cos(angle*.5F)},local.rotation);
    resolveAssetPose(asset,pose);
    return angle/radians;
}

class LookAt {
    struct Joint {
        std::string path;
        Vector3 forward;
        float maximum, weight;
        std::size_t index = 0;
    };
    std::vector<Joint> joints_;
    Vector3 target_{};
    std::string node_;
    nlohmann::json observation_;
public:
    explicit LookAt(const nlohmann::json& config) {
        if (!config.is_object() || config.at("schemaVersion") != 1 ||
            config.contains("targetNode") == config.contains("targetModel"))
            throw std::invalid_argument("lookAt v1 requires one scene node or model target");
        const auto point = [](const nlohmann::json& json) {
            if (!json.is_array() || json.size() != 3) throw std::invalid_argument("Expected lookAt vector");
            const auto v = json.get<Vector3>();
            if (!std::isfinite(internal::dot(v,v))) throw std::invalid_argument("Invalid lookAt vector");
            return v;
        };
        if (config.contains("targetNode")) {
            node_ = config.at("targetNode").get<std::string>();
            if (node_.empty()) throw std::invalid_argument("Empty lookAt target node");
        } else target_ = point(config.at("targetModel"));
        const auto& bones = config.at("bones");
        if (!bones.is_array() || bones.empty() || bones.size() > 16)
            throw std::invalid_argument("lookAt requires one to sixteen joints");
        std::set<std::string> seen;
        for (const auto& bone : bones) {
            Joint joint{bone.at("path"),point(bone.at("localForward")),
                        bone.value("maxAngleDegrees",45.F),bone.value("weight",1.F)};
            if (joint.path.empty() || !seen.insert(joint.path).second ||
                internal::vectorLength(joint.forward) < 1e-6F ||
                !(joint.maximum >= 0 && joint.maximum <= 180 && joint.weight >= 0 && joint.weight <= 1))
                throw std::invalid_argument("Invalid lookAt binding: " + joint.path);
            joint.forward = internal::normalize(joint.forward);
            joints_.push_back(std::move(joint));
        }
    }

    void bind(const LoadedAsset& asset) {
        const auto paths = animationSkeletonPaths(asset);
        for (auto& joint : joints_) {
            const auto it = std::find(paths.begin(),paths.end(),joint.path);
            joint.index = static_cast<std::size_t>(it-paths.begin());
            if (it == paths.end() || asset.nodes[joint.index].usesMatrix)
                throw std::invalid_argument("Missing lookAt TRS path: " + joint.path);
        }
    }

    const std::string& targetNode() const { return node_; }
    const nlohmann::json& observation() const { return observation_; }

    void evaluate(const LoadedAsset& asset, AssetPose& pose, RuntimeBoneLayer& layer, const Matrix4& model,
                  const std::optional<Vector3>& targetWorld, bool observe) {
        observation_ = {};
        if (!node_.empty() && !targetWorld) {
            if (observe) observation_["missingTarget"] = node_;
            return;
        }
        const auto target = node_.empty() ? target_ : foot_plant::untransformPoint(model,*targetWorld);
        if (observe) observation_["targetModel"] = target;
        for (const auto& joint : joints_) {
            const float angle = aimBone(asset,pose,joint.index,joint.forward,target,joint.maximum,joint.weight);
            if (angle > 0)
                layer.bones.push_back({joint.index,asset.nodes[joint.index].name,pose.local[joint.index].rotation});
            if (observe) observation_["bones"].push_back({{"path",joint.path},{"angleDegrees",angle}});
        }
    }
};

} // namespace azurerender
