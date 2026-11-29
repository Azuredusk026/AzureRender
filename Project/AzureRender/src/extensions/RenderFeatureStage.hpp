#pragma once

namespace azurerender {
enum class RenderFeatureStage {
    ComputePrepass, Shadow, SkyAtmosphere, OpaqueScene, WaterSurface, Volumetric, Transparent, PostProcess,
    BeforeScene = ComputePrepass, AfterScene = PostProcess
};

} // namespace azurerender
