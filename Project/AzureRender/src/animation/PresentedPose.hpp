#pragma once
#include "assets/GltfLoader.hpp"
#include "render/RenderContext.hpp"
namespace azurerender {
inline AssetPose samplePresentedAnimationPose(const LoadedAsset& asset,const NodeAnimationFrame& frame,const PreparedAssetAnimations* prepared=nullptr){
    if (frame.inertialPose) return *frame.inertialPose;
    auto result = [&] {
        if (!frame.samples.empty()) return sampleAnimationBlend(asset, frame.samples, prepared);
        if (asset.animations.empty()) return bindAnimationPose(asset);
        auto current = sampleAnimationPose(asset, frame.clip, static_cast<float>(frame.time), frame.loop, prepared);
        if (frame.blend < 1) return blendAnimationPoses(asset,
            sampleAnimationPose(asset, frame.previousClip, static_cast<float>(frame.previousTime), frame.previousLoop, prepared),
            current, frame.blend);
        return current;
    }();
    applyMaskedAnimationLayers(asset, result, frame.clipLayers, prepared);
    return result;
}
}
