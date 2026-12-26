#pragma once

#include "animation/InertializationRequest.hpp"
#include "animation/MaskedAnimation.hpp"
#include "assets/GltfLoader.hpp"
#include <array>
#include <vector>

namespace azurerender {
struct NodeAnimationFrame;

// One evaluator per skeleton. Velocities come from the last two displayed
// local poses, including any unfinished transition. No source clip is needed.
class PoseInertializer {
    using Vec = std::array<float, 3>;
    struct Residual {
        AssetNodePose start;
        Vec linear{}, angular{}, scaleRate{}, previousArc{};
    };
    std::vector<AssetNodePose> older_, last_;
    std::vector<Residual> residuals_;
    const LoadedAsset* asset_ = nullptr;
    double elapsed_ = 0, lastDelta_ = 0;
    std::uint64_t generation_ = 0;

    void interrupt(InertializationRequest request);

public:
    void reset() { *this = {}; }
    bool active() const noexcept { return !residuals_.empty(); }

    void apply(const LoadedAsset& asset, AssetPose& pose, InertializationRequest request, double delta,
               const std::vector<LayerTransformTracks>* tracks = nullptr);
};

// Owned by the animator, reset on model replacement. Layer histories see
// only their own stack prefix, never later layers or procedural corrections.
class GraphLayerHistory {
    std::vector<PoseInertializer> layers_;
    std::vector<LayerTransformTracks> tracks_;
public:
    AssetPose sample(const LoadedAsset&, const NodeAnimationFrame&, const PreparedAssetAnimations*,
                     InertializationRequest, double delta);
};
}
