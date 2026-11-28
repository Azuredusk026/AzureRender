#pragma once

#include "extensions/ExtensionRegistry.hpp"
#include "extensions/IExecutableRenderFeature.hpp"

namespace azurerender {

using ExecutableRenderFeatureRegistry = ExtensionRegistry<IExecutableRenderFeature>;

struct RenderPipelineSelection {
    std::string pipelineId;
    std::vector<std::string> featureIds;
};

// The selected features are attached per view in registry dependency order.
// Selection must include every registered dependency of an enabled feature.
[[nodiscard]] std::unique_ptr<ISceneRenderer> createRenderPipeline(
    const SceneRendererRegistry& renderers, const ExecutableRenderFeatureRegistry& features,
    const RenderPipelineSelection& selection);

[[nodiscard]] std::unique_ptr<ISceneRenderer> adaptLegacyRenderer(std::unique_ptr<ISceneRenderer> renderer);

}  // namespace azurerender
