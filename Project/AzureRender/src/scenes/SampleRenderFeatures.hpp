#pragma once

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

std::unique_ptr<ISceneRenderer> createSampleFeaturePipeline(const std::vector<std::string>& features);
void recordSampleShadow(const RenderContext& context, rhi::ICommandRecorder& recorder);
void recordSampleColor(const RenderContext& context, rhi::ICommandRecorder& recorder, SkyPass* sky);

}  // namespace azurerender
