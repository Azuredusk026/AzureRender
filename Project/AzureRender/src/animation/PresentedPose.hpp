#pragma once
#include "assets/GltfLoader.hpp"
#include "animation/LayerPathCache.hpp"
#include "render/RenderContext.hpp"
namespace azurerender {
inline AssetPose samplePresentedAnimationPose(const LoadedAsset& asset,const NodeAnimationFrame& frame,const PreparedAssetAnimations* prepared=nullptr,
                                             LayerPathCache* cache=nullptr){
    if (frame.inertialPose) return *frame.inertialPose;
    auto result = [&] {
        if (asset.animations.empty()) return bindAnimationPose(asset);
        if (!frame.samples.empty()) return sampleAnimationBlend(asset, frame.samples, prepared);
        // Direct preview requests carry clip fields rather than a graph instance.
        std::vector<AnimationClipSample> plan;
        if (frame.blend < 1)
            plan.push_back({frame.previousClip, frame.previousTime, 1 - frame.blend, frame.previousLoop});
        plan.push_back({frame.clip, frame.time, frame.blend, frame.loop});
        return sampleAnimationBlend(asset, plan, prepared);
    }();
    applyMaskedAnimationLayers(asset, result, frame.clipLayers, prepared, cache);
    return result;
}
}
