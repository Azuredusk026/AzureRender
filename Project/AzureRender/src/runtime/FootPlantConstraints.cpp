#include "runtime/RuntimeFootPlant.hpp"
#include "animation/OzzLegIK.hpp"
#include "animation/FootPlantPelvis.hpp"

namespace azurerender {
using namespace internal;

bool FootPlantFrame::solve(RuntimeFootPlant::Leg& leg, const FootPlantTarget& target, bool trackingAnchor) {
    const auto& asset=*feet.mesh;
    const auto& ankle=pose.nodeWorldMatrices[leg.joints[2]];
    const auto anchor=foot_plant::untransformPoint(model,target.position);
    const auto forward=trackingAnchor ? foot_plant::untransformVector(model,leg.lockedForward) :
        subtract(transformPosition(ankle,leg.forward),foot_plant::origin(ankle));
    const auto priorUp=subtract(transformPosition(ankle,leg.up),foot_plant::origin(ankle));
    const auto up=normalize(trackingAnchor ? foot_plant::untransformVector(model,leg.lockedUp) : priorUp);
    const auto tangent=subtract(forward,scaleVector(up,dot(forward,up)));
    const auto ankleForward=vectorLength(tangent)>1e-4F ? normalize(tangent) : feet.pole;
    if (!ozz_leg::reach(pose,leg.joints,{anchor,feet.pole,leg.kneeAxis,target.weight,1.F})) return false;
    resolveAssetPose(asset,pose);
    ozz_leg::orient(pose,leg.joints[2],leg.forward,leg.up,ankleForward,up,target.weight);
    if (trackingAnchor && leg.toeJoint) {
        using namespace ozz::math;
        auto& rotation=pose.local[*leg.toeJoint].rotation;
        const auto from=simd_float4::LoadPtrU(rotation.data());
        auto to=simd_float4::LoadPtrU(leg.lockedToe.data());
        if (GetX(Dot4(from,to))<0) to=-to;
        StorePtrU(Normalize4(Lerp(from,to,simd_float4::Load1(target.weight))),rotation.data());
    }
    resolveAssetPose(asset,pose);
    return true;
}

float FootPlantFrame::pelvisDrop(const std::array<LegInput,2>& inputs) {
    if (!feet.pelvis) return 0;
    auto& pelvis=*feet.pelvis;
    float requested=0;
    for (unsigned i=0; i<2; ++i) {
        const auto& leg=feet.legs[i];
        const auto& in=inputs[i];
        if (in.confidence<(leg.state.planted ? feet.settings.release : feet.settings.acquire)) continue;
        auto anchor=leg.state.planted ? std::optional{leg.state.anchor} : in.restingAnchor;
        if (!anchor && in.contact) anchor=footSupportTarget(in.ankle,in.contact->lift);
        if (!anchor || vectorLength(subtract(*anchor,in.ankle))>feet.settings.maximumCorrection) continue;
        const auto joint=[&](unsigned slot) {
            return transformPosition(model,foot_plant::origin(pose.nodeWorldMatrices[leg.joints[slot]]));
        };
        requested=std::max(requested,requiredPelvisDrop(joint(0),joint(1),in.ankle,*anchor,pelvis.maximumDrop));
    }
    pelvis.drop=smoothPelvisDrop(pelvis.drop,requested,delta,pelvis.response);
    if (pelvis.drop<=1e-6F) return 0;
    const auto& asset=*feet.mesh;
    const auto parent=asset.nodes[pelvis.index].parent;
    const auto space=parent<0 ? model : multiply(model,pose.nodeWorldMatrices[parent]);
    auto& local=pose.local[pelvis.index].translation;
    local=addVectors(local,foot_plant::untransformVector(space,{0,-pelvis.drop,0}));
    resolveAssetPose(asset,pose);
    return pelvis.drop;
}

} // namespace azurerender
