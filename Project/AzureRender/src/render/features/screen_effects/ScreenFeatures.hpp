#pragma once

#include "render/ResourceAccessProfile.hpp"
#include "render/ScreenLensSettings.hpp"
#include "render/features/screen_effects/DisplayGeometry.hpp"
#include "render/features/screen_effects/DisplayPipelines.hpp"
#include "render/features/screen_effects/ScreenComposition.hpp"
#include "render/features/screen_effects/ScreenEffectInputs.hpp"

#include <memory>

namespace azurerender {

class BloomPyramid;
class DisplayBindings;
class Layered2D;
struct Layered2DScene;
struct Layered2DState;
struct RenderContext;
struct RenderedView;
struct RendererProfile;
class RenderTargetPool;
struct SceneUpscalingHistory;
class SpatialAntiAliasing;
struct ViewFrameInput;

// Fixed for one output generation. The owner drains that generation before
// changing the render pass, extent or the target pool.
struct ScreenConfiguration {
    DisplayPipelines::Targets passes{};
    VkFormat format{};
    VkExtent2D extent{};
    VkSampler sampler{};
    RenderDeviceCapabilities::ScreenSampling sampling{};
    std::uint32_t bloomLevels = 0;
    VkDeviceSize bloomBudget = 0;
    float bloomSpread = .6F;
    bool wideBloom = false;
};

struct ScreenSample {
    VkImageView view{};
    RenderGraph::ResourceId resource = UINT32_MAX;
};

struct ScreenFrameInput {
    ScreenOutput output;
    GroundGridUniform grid;
    ScreenEffectInputs effects;
    FrameHoldView hold{};
    ScreenLensSettings lens;
    bool uniformBlur = false;
    float effectTime = 0;
    std::shared_ptr<const Layered2DScene> layers;
    const Layered2DState* layerState = nullptr;
    std::filesystem::path layerDirectory;
    DisplayPipelines::Bloom bloom = DisplayPipelines::Bloom::Scene;
    SpatialAntiAliasing* spatial = nullptr;
    SceneUpscalingHistory* upscaling = nullptr;
    VkBuffer hudBuffer{};
    VkDeviceSize hudOffset{};
    std::uint32_t hudCount = 0;
    std::uint64_t submitted = 0, completed = 0;
    // Secondary views are declared after the primary scene. Their samples
    // then belong to this graph only.
    std::function<std::optional<ScreenSample>(RenderGraph&)> secondaryViews;
};

struct ScreenStatus {
    const BloomPyramid* bloom = nullptr;
    const DisplayBindings* bindings = nullptr;
    Layered2D* layers = nullptr;
    std::string bloomFallback;
    unsigned bloomSpread = 0, appliedLevels = 0;
    float scatter() const noexcept { return bloom ? bloomSpread / 255.F : .6F; }
};

class ScreenFeatures final {
public:
    ScreenFeatures(const RenderContext&, const RenderTargetPool&, ScreenConfiguration, const RendererProfile&);
    ~ScreenFeatures();
    ScreenFeatures(const ScreenFeatures&) = delete;
    ScreenFeatures& operator=(const ScreenFeatures&) = delete;
    const ScreenStatus& status() const noexcept;
    void prepare(const RendererProfile&, const ViewFrameInput&);
    std::size_t declare(RenderGraph&, const ViewFrameInput&, const RenderedView&);
    void submitted(std::uint64_t) noexcept;
    void abandoned() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace azurerender
