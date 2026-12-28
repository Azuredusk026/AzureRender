#pragma once

#include "animation/AnimationClipSample.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct AssetPose;
struct LoadedAsset;
class PreparedAssetAnimations;

namespace azurerender {

enum class AnimationClipLayerBlend : std::uint8_t { Override, Additive };

struct AnimationClipLayer {
    std::string id;
    std::vector<std::string> bones;
    std::uint32_t clip = 0;
    float weight = 1;
    double rate = 1;
    bool loop = true;
    AnimationClipLayerBlend blendMode = AnimationClipLayerBlend::Override;
    float referenceSeconds = 0;
    // v7 only. Keep authored paths separate from the bound, dense node mask.
    std::vector<float> boneWeights, nodeWeights;
    std::vector<AnimationClipSample> graphClips;
    // glTF stores all shape weights together; imported clips may key a subset.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> morphChannels;
};

struct AnimationClipLayerFrame {
    std::shared_ptr<const AnimationClipLayer> layer;
    double time = 0;
    std::string state;
    std::vector<AnimationClipSample> samples;
    std::uint64_t generation = 0;
    double interruptionSeconds = 0;
    // Live inputs belong to a sampled frame. The bound mask stays immutable.
    float gain = 1.F;
    float effectiveWeight() const noexcept { return layer->weight * gain; }
};

struct LayerTransformTracks {
    bool translation = false, rotation = false, scale = false;
};

// Accumulate local channels, then resolve world transforms once after the stack.
void applyAnimationGraphLayer(const LoadedAsset&, AssetPose&, const AnimationClipLayerFrame&,
                              const PreparedAssetAnimations*, std::vector<LayerTransformTracks>* = nullptr);

[[nodiscard]] std::vector<std::string> animationSkeletonPaths(const LoadedAsset&);
void validateMaskedAnimationLayers(const LoadedAsset&, const std::vector<AnimationClipLayerFrame>&);
void applyMaskedAnimationLayers(const LoadedAsset&, AssetPose&, const std::vector<AnimationClipLayerFrame>&,
                               const PreparedAssetAnimations* prepared = nullptr);

}
