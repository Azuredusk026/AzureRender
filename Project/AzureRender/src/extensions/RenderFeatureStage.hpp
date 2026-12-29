#pragma once

#include <array>
#include <cstdint>

namespace azurerender {
enum class RenderFeatureStage {
    ComputePrepass, Shadow, SkyAtmosphere, OpaqueScene, WaterSurface, Volumetric, Transparent, PostProcess,
    BeforeScene = ComputePrepass, AfterScene = PostProcess
};

// Events order declarations. They neither retain a pass nor insert a graph edge.
enum class RenderPassEvent : std::uint16_t {
    BeforeComputePrepass = 0, ComputePrepass = 50, AfterComputePrepass = 75,
    BeforeShadows = 100, Shadows = 150, AfterShadows = 175,
    BeforeSky = 200, Sky = 250, AfterSky = 275,
    BeforeGbuffer = 300, Gbuffer = 350, AfterGbuffer = 375,
    BeforeWater = 400, Water = 450, AfterWater = 475,
    BeforeVolumetrics = 500, Volumetrics = 550, AfterVolumetrics = 575,
    BeforeTransparents = 600, Transparents = 650, AfterTransparents = 675,
    BeforePostProcess = 700, PostProcess = 750, AfterPostProcess = 775
};

struct RenderStageEvent {
    RenderFeatureStage stage;
    RenderPassEvent event;
};

inline constexpr std::array<RenderStageEvent, 8> kRenderStageEvents{{
    {RenderFeatureStage::ComputePrepass, RenderPassEvent::ComputePrepass},
    {RenderFeatureStage::Shadow, RenderPassEvent::Shadows},
    {RenderFeatureStage::SkyAtmosphere, RenderPassEvent::Sky},
    {RenderFeatureStage::OpaqueScene, RenderPassEvent::Gbuffer},
    {RenderFeatureStage::WaterSurface, RenderPassEvent::Water},
    {RenderFeatureStage::Volumetric, RenderPassEvent::Volumetrics},
    {RenderFeatureStage::Transparent, RenderPassEvent::Transparents},
    {RenderFeatureStage::PostProcess, RenderPassEvent::PostProcess}
}};

constexpr RenderPassEvent defaultPassEvent(RenderFeatureStage stage) noexcept {
    for (const auto& entry : kRenderStageEvents)
        if (entry.stage == stage) return entry.event;
    return RenderPassEvent::AfterPostProcess;
}

} // namespace azurerender
