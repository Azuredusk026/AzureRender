#pragma once

#include "extensions/ExtensionRegistry.hpp"
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/RenderPipelineSelection.hpp"

namespace azurerender {

using ExecutableRenderFeatureRegistry = ExtensionRegistry<IExecutableRenderFeature>;

[[nodiscard]] std::unique_ptr<ISceneRenderer> composeRenderPipeline(
    const std::function<std::unique_ptr<ISceneRenderer>()>& createRenderer,
    const ExecutableRenderFeatureRegistry& features, const RenderPipelineSelection& selection);

// The selected features are attached per view in registry dependency order.
// Selection must include every registered dependency of an enabled feature.
[[nodiscard]] std::unique_ptr<ISceneRenderer> createRenderPipeline(
    const SceneRendererRegistry& renderers, const ExecutableRenderFeatureRegistry& features,
    const RenderPipelineSelection& selection);

[[nodiscard]] std::unique_ptr<ISceneRenderer> adaptLegacyRenderer(std::unique_ptr<ISceneRenderer> renderer);

}  // namespace azurerender
