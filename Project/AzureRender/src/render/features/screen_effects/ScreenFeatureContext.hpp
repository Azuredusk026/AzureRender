#pragma once

#include "extensions/RenderPipeline.hpp"
#include "render/BloomPyramid.hpp"
#include "render/SubmissionRetirement.hpp"
#include "render/UniversalFrameData.hpp"
#include "render/ViewRenderer.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"

namespace azurerender::screen {

struct ResolvedDisplay {
    std::uint32_t mask;
    unsigned history;
    bool temporal, multisample;
};

inline constexpr RenderGraphKey<ResolvedDisplay> resolvedDisplay{"azure.screen.display"};
inline constexpr RenderGraphKey<BloomPyramid::Inputs> bloomInputs{"azure.screen.bloom"};
inline constexpr RenderGraphKey<ScreenSample> secondaryColor{"azure.screen.secondary"};
inline constexpr RenderGraphKey<ScreenSample> opaqueColor{"azure.screen.opaque"};

// One scope per output generation. Graph callbacks copy scalar parameters
// and reference only resources owned for at least that submission.
struct Scope {
    const RenderTargetPool& targets;
    ScreenConfiguration config;
    ScreenStatus status;
    SubmissionRetirement retired;
    const ViewFrameInput* view = nullptr;
    ScreenComposition composition;
    ScreenDraw hud;
    const DisplayPipelines* display = nullptr;
    VkImageView bloomView{};
    VkSampler bloomSampler{};

    const ScreenFrameInput& input() const { return *view->screen; }
    const RenderContext& context() const { return view->context; }
    const RenderSettings& settings() const { return *view->frame.renderSettings; }
    float seconds() const { return static_cast<float>(view->frame.timeSeconds); }
    bool encodeSrgb() const {
        return config.format != VK_FORMAT_B8G8R8A8_SRGB && config.format != VK_FORMAT_R8G8B8A8_SRGB;
    }
};

template<class Feature>
void install(ExecutableRenderFeatureRegistry& registry, Scope& scope, std::vector<std::string> dependencies = {}) {
    registry.registerFactory({Feature::id, registry.kApiVersion, {"screen"}, std::move(dependencies)},
        [&scope] { return std::make_unique<Feature>(scope); });
}

void registerBloomFeature(ExecutableRenderFeatureRegistry&, Scope&);
void registerDisplayFeatures(ExecutableRenderFeatureRegistry&, Scope&);
void registerEffectFeatures(ExecutableRenderFeatureRegistry&, Scope&);
void registerFrameHold(ExecutableRenderFeatureRegistry&, Scope&);

} // namespace azurerender::screen
