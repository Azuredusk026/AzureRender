#pragma once

#include "animation/FootPlant.hpp"
#include "animation/FootPlantPelvis.hpp"
#include "animation/OzzLegIK.hpp"

namespace azurerender::foot_plant {

inline bool alignAnkle(const LoadedAsset& asset, AssetPose& pose, std::size_t index,
                       const Matrix4& model, const std::array<Vector3,2>& axes, float weight) {
    const auto forward = internal::normalize(untransformVector(model,axes[0]));
    const auto up = internal::normalize(untransformVector(model,axes[1]));
    if (!ozz_leg::orient(pose,index,{1,0,0},{0,1,0},forward,up,weight)) return false;
    resolveAssetPose(asset,pose);
    return true;
}

inline bool constrainLeg(const LoadedAsset& asset, AssetPose& pose,
    const std::array<std::size_t,3>& joints, const Matrix4& model, const FootPlantTarget& target,
    const std::array<Vector3,2>& axes, float soften=1.F) {
    constexpr Vector3 pole{0,0,1};
    const auto bind=ozz_leg::calibrate(bindAnimationPose(asset),joints,pole);
    if (!bind || !ozz_leg::reach(pose,joints,{untransformPoint(model,target.position),
                                            pole,bind->kneeAxis,target.weight,soften})) return false;
    resolveAssetPose(asset,pose);
    return alignAnkle(asset,pose,joints[2],model,axes,target.weight);
}

struct TwoBoneKnee { Vector3 knee, ankle; };

inline std::optional<TwoBoneKnee> solveTwoBoneKnee(
    const Vector3& hip, const Vector3& knee, const Vector3& ankle, const Vector3& target) {
    using namespace internal;
    if (std::min(vectorLength(subtract(knee,hip)),vectorLength(subtract(ankle,knee)))<1e-5F)
        return {};
    LoadedAsset asset;
    asset.nodes.resize(3);
    asset.nodes[0].translation=hip;
    asset.nodes[1].parent=0;
    asset.nodes[1].translation=subtract(knee,hip);
    asset.nodes[2].parent=1;
    asset.nodes[2].translation=subtract(ankle,knee);
    auto pose=bindAnimationPose(asset);
    static constexpr Matrix4 identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    if (!constrainLeg(asset,pose,{0,1,2},identity,{target,1},{{{1,0,0},{0,1,0}}},.99999F))
        return {};
    return TwoBoneKnee{origin(pose.nodeWorldMatrices[1]),origin(pose.nodeWorldMatrices[2])};
}

} // namespace azurerender::foot_plant
