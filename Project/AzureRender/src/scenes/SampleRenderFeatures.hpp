#pragma once
#include "extensions/RenderPipeline.hpp"

#include <memory>
#include <string>
#include <vector>

namespace azurerender {

class ISceneRenderer;
class SkyPass;
struct RenderContext;
namespace rhi { class ICommandRecorder; }

inline constexpr char kSampleFeaturePipeline[] = "sample.features";
inline constexpr char kSampleWorldSky[] = "sample.world-sky";
inline constexpr char kSampleShadowClear[] = "sample.shadow-clear";
inline constexpr RenderGraphKey<VkQueryPool> kSampleSkyTiming{"sample.sky-time"};

void registerSampleRenderFeatures(ExecutableRenderFeatureRegistry& registry);
void recordSampleShadow(const RenderContext& context, rhi::ICommandRecorder& recorder);
void recordSampleColor(const RenderContext& context, rhi::ICommandRecorder& recorder, SkyPass* sky,
                       VkQueryPool timestamps);

}  // namespace azurerender
