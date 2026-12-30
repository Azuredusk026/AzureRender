#pragma once

#include "render/CameraViewDescriptor.hpp"
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

struct LoadedAsset;
struct AssetPose;

namespace azurerender {
struct TemporalPreparedFrame;

// Standardized scene state the engine can read from a scene renderer for
// editor integration (picking, gizmos, HUD). A renderer without pickable
// geometry (e.g. the blackhole renderer) leaves the pointer null.
struct RendererSceneState {
    std::uint32_t accumulatedSamples=0,targetSamples=0;
    struct Pickable { std::string node; const LoadedAsset* asset=nullptr; std::array<float,16> model{}; const AssetPose* pose=nullptr; std::array<float,2> morph{}; };
    std::vector<Pickable> pickables;
    const LoadedAsset* asset = nullptr;
    const float* modelMatrix = nullptr;  // 16 floats, column-major
    std::int32_t selectedPrimitiveIndex = -1;
    std::size_t primitiveCount = 0;
    const TemporalPreparedFrame* temporalFrame = nullptr;
};

// Declares what a scene renderer needs from the engine-owned frame.
// The engine uses this to decide which attachments/passes exist before the
// renderer is loaded, so a scene renderer can never silently depend on a
// resource the engine does not provide.
struct SceneRendererCapabilities {
    static constexpr std::uint32_t kApiVersion = 21;

    bool requiresSceneDepth = true;
    bool requiresSceneNormal = true;
    // Diagnostic view names shown by the engine HUD / technical sequence.
    // Index 0 must be the Beauty (final composite) name.
    std::vector<std::string> diagnosticViewNames;
    bool supportsProjectionOffset=false;
    bool supportsMotionVectors=false;
    bool supportsMultisampleShading=false;
    bool supportsMaterialDisplayTransform=false;
    bool supportsMaterialLightingReception=false;
    bool supportsNprRampComposition=false;
    bool supportsMaterialCoverage=false;
    bool supportsReferenceCamera=false;
};
inline void validateSceneRendererCamera(const SceneRendererCapabilities& capabilities,const CameraViewDescriptor& camera){
    if(camera.referenceCalibration&&!capabilities.supportsReferenceCamera)
        throw std::invalid_argument("Scene renderer does not support reference camera calibration");
    if((camera.projectionOffsetX!=0||camera.projectionOffsetY!=0)&&!capabilities.supportsProjectionOffset)
        throw std::invalid_argument("Scene renderer does not support camera projection offsets");
}

inline void validateSceneRendererCapabilities(
    const SceneRendererCapabilities& capabilities) {
    if (capabilities.diagnosticViewNames.empty()
        || capabilities.diagnosticViewNames.front() != "Beauty") {
        throw std::invalid_argument(
            "Scene renderer diagnostic view 0 must be Beauty");
    }
}
} // namespace azurerender
