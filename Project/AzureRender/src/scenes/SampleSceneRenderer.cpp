#include "SampleSceneRenderer.hpp"

#include <stdexcept>

namespace azurerender {

SceneRendererCapabilities SampleSceneRenderer::capabilities() const {
    SceneRendererCapabilities capabilities;
    capabilities.diagnosticViewNames = {"Beauty"};
    capabilities.supportsProjectionOffset=true;
    return capabilities;
}

void SampleSceneRenderer::onLoad(const RenderContext& context) {
    if (loaded_) {
        throw std::logic_error("Sample renderer is already loaded");
    }
    if (context.device == VK_NULL_HANDLE
        || context.sceneRenderPass == VK_NULL_HANDLE) {
        throw std::invalid_argument("Sample renderer requires a valid host context");
    }
    if (mode_ == SampleSceneMode::Legacy) sky_.load(context);
    loaded_ = true;
}

bool SampleSceneRenderer::reuseScene(const RenderContext& context) {
    return loaded_ && context.scene.resources.empty() &&
           (!context.renderSettings || sky_.accepts(context.renderSettings->sky));
}

void SampleSceneRenderer::onSwapchainRecreate(const RenderContext& context) {
    if (!loaded_ || context.sceneRenderPass == VK_NULL_HANDLE) {
        throw std::logic_error("Sample renderer recreate outside loaded lifecycle");
    }
    if (mode_ == SampleSceneMode::Legacy) sky_.resize(context);
}

void SampleSceneRenderer::updateFrame(const SceneFrameData& frame) {
    if (!loaded_) {
        throw std::logic_error("Sample renderer update before load");
    }
    if (mode_ == SampleSceneMode::Legacy) sky_.update(frame);
}

void SampleSceneRenderer::recordScene(const RenderContext& context) {
    if (!loaded_ || context.commands == nullptr
        || context.sceneFramebuffer == VK_NULL_HANDLE) {
        throw std::logic_error("Sample renderer record outside valid frame");
    }
    const bool legacy = mode_ == SampleSceneMode::Legacy;
    if (legacy) recordSampleShadow(context, *context.commands);
    recordSampleColor(context, *context.commands, legacy ? &sky_ : nullptr,
                      context.gpuTimingEnabled ? context.timestampQueryPool : VK_NULL_HANDLE);
}

void SampleSceneRenderer::registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                         const RenderContext& context) {
    if (mode_ != SampleSceneMode::FeatureColor) ISceneRenderer::registerPasses(graph, resources, context);
}

void SampleSceneRenderer::registerStagePasses(RenderFeatureStage stage, RenderGraph& graph,
                                              const SceneGraphResources& resources, const RenderContext& context,
                                              RenderGraphBlackboard& board) {
    // Only delegate the view's scene timestamps when the sky replaces the base color pass.
    if (stage == RenderFeatureStage::SkyAtmosphere && mode_ == SampleSceneMode::FeatureColor &&
        context.gpuTimingEnabled && context.timestampQueryPool != VK_NULL_HANDLE) {
        board.publish(kSampleSkyTiming, context.timestampQueryPool);
    }
    ISceneRenderer::registerStagePasses(stage, graph, resources, context, board);
}

void SampleSceneRenderer::onUnload(const RenderContext&) {
    if (mode_ == SampleSceneMode::Legacy) sky_.release();
    loaded_ = false;
}

}  // namespace azurerender
