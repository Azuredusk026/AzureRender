#pragma once

#include "render/MainLightShadowLayout.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "render/RenderCamera.hpp"
#include "render/RenderGraphBlackboard.hpp"
#include "render/RenderSettings.hpp"
#include "render/UniversalResourceData.hpp"
#include "scene/SceneDescription.hpp"

#include <vulkan/vulkan.h>
#include <memory>
#include <vector>

namespace azurerender {

struct SceneFrameData;
struct RenderViewContext;
struct RenderFrameContext;

struct UniversalCameraData {
    RenderCamera camera;
    VkExtent2D renderExtent{};
    VkExtent2D projectionExtent{};
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    std::uint32_t frameSlot = 0;
    std::shared_ptr<const FeatureSettingsBag> featureSettings;
};

struct UniversalLightData {
    // Alias the immutable scene snapshot without copying lights for each feature.
    std::shared_ptr<const std::vector<scene::SceneLightDesc>> lights;
    bool sceneLightingEnabled = false;
    float localLightStrength = 1.F;
};

struct UniversalShadowData {
    std::uint32_t atlas = UINT32_MAX;
    std::uint32_t mapSize = 0;
    std::uint32_t cascadeCount = 0;
    MainLightShadowFilter filter = MainLightShadowFilter::ContactHardening;
    float distance = 100.F;
    ShadowSettings settings;
};

namespace universal {
inline constexpr RenderGraphKey<UniversalCameraData> camera{"azure.frame.camera"};
inline constexpr RenderGraphKey<UniversalResourceData> resources{"azure.frame.resources"};
// Resolved attachments and the optional opaque snapshot have independent
// lifetimes. Neither aliases the multisampled source IDs on the board.
inline constexpr RenderGraphKey<UniversalResourceData> resolved{"azure.frame.resolved"};
inline constexpr RenderGraphKey<std::uint32_t> opaqueColor{"azure.frame.opaque-color"};
inline constexpr RenderGraphKey<UniversalLightData> lighting{"azure.frame.lighting"};
inline constexpr RenderGraphKey<UniversalShadowData> shadows{"azure.frame.shadows"};
} // namespace universal

// Retain only frozen inputs between update and declaration. The caller owns
// the per-view board and all resource IDs are resolved at declaration time.
class UniversalFrameData final {
public:
    void update(const SceneFrameData& frame);
    void publish(const RenderViewContext& view, const RenderFrameContext& frame,
                 const UniversalResourceData& resources) const;

private:
    UniversalCameraData camera_;
    UniversalLightData lighting_;
    UniversalShadowData shadows_;
    bool hasSettings_ = false;
};
} // namespace azurerender
