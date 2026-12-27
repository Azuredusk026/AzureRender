#pragma once
#include "animation/MaskedAnimation.hpp"

namespace azurerender {

// Graph tracks and morph masks use node indices. A name needs to be unique
// only when a transform mask actually addresses that path.
[[nodiscard]] std::vector<std::string> animationLayerPaths(const LoadedAsset&);

// Owned by one pose stack. Resolve names lazily, after an enabled layer
// requests them. A mesh change starts a new cache even for equal node counts.
class LayerPathCache {
public:
    const std::vector<std::string>& paths(const LoadedAsset& asset);
private:
    const LoadedAsset* source_ = nullptr;
    std::vector<std::string> paths_;
};

void applyMaskedAnimationLayers(const LoadedAsset&, AssetPose&, const std::vector<AnimationClipLayerFrame>&,
                                const PreparedAssetAnimations*, LayerPathCache*);

} // namespace azurerender
