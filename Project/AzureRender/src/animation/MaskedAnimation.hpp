#pragma once

#include <cstdint>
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
};

struct AnimationClipLayerFrame {
    std::shared_ptr<const AnimationClipLayer> layer;
    double time = 0;
};

[[nodiscard]] std::vector<std::string> animationSkeletonPaths(const LoadedAsset&);
void validateMaskedAnimationLayers(const LoadedAsset&, const std::vector<AnimationClipLayerFrame>&);
void applyMaskedAnimationLayers(const LoadedAsset&, AssetPose&, const std::vector<AnimationClipLayerFrame>&,
                               const PreparedAssetAnimations* prepared = nullptr);

}
