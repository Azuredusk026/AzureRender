#include "scenes/SampleRenderFeatures.hpp"

#include "extensions/RenderPipeline.hpp"
#include "scenes/SampleSceneRenderer.hpp"

#include <algorithm>

namespace azurerender {
namespace {

bool hasShadowTarget(const RenderContext& context) {
    return context.shadowRenderPass != VK_NULL_HANDLE && context.shadowFramebuffer != VK_NULL_HANDLE;
}

rhi::RenderPassBeginDesc shadowClearPass(const RenderContext& context) {
    VkClearValue depth{};
    depth.depthStencil = {1.0F, 0};
    return {context.shadowRenderPass, context.shadowFramebuffer,
            {context.shadowMapSize, context.shadowMapSize}, {depth}};
}

class ShadowClearFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return kSampleShadowClear; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::BeforeScene; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override {}
    void detach(const RenderContext&) noexcept override {}

    void declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                       const RenderContext& context, RenderGraphBlackboard&) override {
        if (!hasShadowTarget(context)) return;
        const auto pass = graph.addCommandPass(kSampleShadowClear, [context](rhi::ICommandRecorder& recorder) {
            recordSampleShadow(context, recorder);
        });
        graph.attachment(pass, resources.shadow, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
};

class WorldSkyFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return kSampleWorldSky; }
    void attach(const RenderContext& context) override { sky_.load(context); }
    void resize(const RenderContext& context) override { sky_.resize(context); }
    void prepare(const SceneFrameData& frame) override { sky_.update(frame); }
    void detach(const RenderContext&) noexcept override { sky_.release(); }

    void declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                       const RenderContext& context, RenderGraphBlackboard&) override {
        const auto pass = graph.addCommandPass(kSampleWorldSky, [this, context](rhi::ICommandRecorder& commands) {
            recordSampleColor(context, commands, &sky_);
        });
        declareSceneAttachments(graph, pass, resources);
    }

private:
    SkyPass sky_;
};

}  // namespace

void recordSampleShadow(const RenderContext& context, rhi::ICommandRecorder& recorder) {
    if (!hasShadowTarget(context)) return;
    if (recorder.supportsDynamicRendering() && context.shadowFormat == VK_FORMAT_D32_SFLOAT &&
        context.shadowImage != VK_NULL_HANDLE && context.shadowImageView != VK_NULL_HANDLE) {
        rhi::ImageBarrierDesc barrier{};
        barrier.image = context.shadowImage;
        barrier.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        recorder.imageBarrier(barrier);
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = context.shadowImageView;
        depth.imageLayout = barrier.newLayout;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0F, 0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {context.shadowMapSize, context.shadowMapSize};
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &depth;
        recorder.beginDynamicRendering(rendering);
        recorder.endDynamicRendering();
        barrier.oldLayout = depth.imageLayout;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        barrier.srcStageMask = barrier.dstStageMask;
        barrier.srcAccessMask = barrier.dstAccessMask;
        barrier.dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        recorder.imageBarrier(barrier);
        return;
    }
    recorder.beginRenderPass(shadowClearPass(context));
    recorder.endRenderPass();
}

void recordSampleColor(const RenderContext& context, rhi::ICommandRecorder& recorder, SkyPass* sky) {
    const bool timing = context.gpuTimingEnabled && context.timestampQueryPool != VK_NULL_HANDLE;
    if (timing) recorder.writeTimestamp(context.timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    VkClearValue color{};
    color.color = {{0.025F, 0.045F, 0.065F, 1.0F}};
    VkClearValue depth{};
    depth.depthStencil = {1.0F, 0};
    VkClearValue normal{};
    normal.color = {{0.5F, 0.5F, 1.0F, 0.0F}};
    rhi::RenderPassBeginDesc pass{context.sceneRenderPass, context.sceneFramebuffer,
                                 context.renderExtent, {color, depth, normal}};
    if (context.displayMaskEnabled) pass.clearValues.push_back(sceneDisplayMaskClearValue());
    recorder.beginRenderPass(pass);
    recorder.setViewport(static_cast<float>(context.renderExtent.width), static_cast<float>(context.renderExtent.height));
    recorder.setScissor(context.renderExtent);
    if (sky) sky->draw(recorder);
    recorder.endRenderPass();
    if (timing) recorder.writeTimestamp(context.timestampQueryPool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
}

std::unique_ptr<ISceneRenderer> createSampleFeaturePipeline(const std::vector<std::string>& featureIds) {
    const bool worldSky = std::find(featureIds.begin(), featureIds.end(), kSampleWorldSky) != featureIds.end();
    SceneRendererRegistry renderers;
    renderers.registerFactory({kSampleFeaturePipeline, SceneRendererRegistry::kApiVersion,
                               {"sdk-example", "capture"}, {}}, [worldSky] {
        return std::make_unique<SampleSceneRenderer>(worldSky ? SampleSceneMode::FeatureColor : SampleSceneMode::ClearColor);
    });
    ExecutableRenderFeatureRegistry features;
    features.registerFactory({kSampleShadowClear, 1, {"shadow.clear"}, {}},
                             [] { return std::make_unique<ShadowClearFeature>(); });
    features.registerFactory({kSampleWorldSky, 1, {"sky.background"}, {}},
                             [] { return std::make_unique<WorldSkyFeature>(); });
    return createRenderPipeline(renderers, features, {kSampleFeaturePipeline, featureIds});
}

}  // namespace azurerender
