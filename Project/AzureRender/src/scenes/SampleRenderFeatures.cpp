#include "scenes/SampleRenderFeatures.hpp"

#include "extensions/RenderPipeline.hpp"
#include "render/UniversalFrameData.hpp"
#include "scenes/SampleSceneRenderer.hpp"

#include <algorithm>

namespace azurerender {
namespace {

// A deferred pass retains only the handles it will record. The view owner
// retires those handles with the frame, independently of the declaration board.
struct ShadowTarget {
    VkRenderPass shadowRenderPass;
    VkFramebuffer shadowFramebuffer;
    std::uint32_t shadowMapSize;
    VkFormat shadowFormat;
    VkImage shadowImage;
    VkImageView shadowImageView;

    explicit ShadowTarget(const RenderViewContext& view)
        : shadowRenderPass(view.shadowRenderPass), shadowFramebuffer(view.shadowFramebuffer),
          shadowMapSize(view.shadowMapSize), shadowFormat(view.shadowFormat),
          shadowImage(view.shadowImage), shadowImageView(view.shadowImageView) {}
    explicit operator bool() const { return shadowRenderPass && shadowFramebuffer; }
    void clear(rhi::ICommandRecorder& recorder) const;
};

struct ColorTarget {
    VkRenderPass sceneRenderPass;
    VkFramebuffer sceneFramebuffer;
    VkExtent2D renderExtent;
    bool displayMaskEnabled;

    ColorTarget(const RenderViewContext& view, const RenderFrameBindings& frame)
        : sceneRenderPass(view.sceneRenderPass), sceneFramebuffer(frame.sceneFramebuffer),
          renderExtent(view.renderExtent), displayMaskEnabled(view.displayMaskEnabled) {}
    void draw(rhi::ICommandRecorder& recorder, SkyPass* sky, VkQueryPool timestamps) const;
};

rhi::RenderPassBeginDesc shadowClearPass(const ShadowTarget& context) {
    VkClearValue depth{};
    depth.depthStencil = {1.0F, 0};
    return {context.shadowRenderPass, context.shadowFramebuffer,
            {context.shadowMapSize, context.shadowMapSize}, {depth}};
}

class ShadowClearFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return kSampleShadowClear; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::Shadow; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override {}
    void detach(const RenderContext&) noexcept override {}

    void declarePasses(RenderGraph& graph, const SceneGraphResources&,
                       const RenderContext& context, RenderGraphBlackboard& board) override {
        const ShadowTarget target(context.viewContext());
        if (!target) return;
        const auto& shadow = board.require(universal::shadows);
        const auto pass = graph.addCommandPass(kSampleShadowClear, [target](rhi::ICommandRecorder& recorder) {
            target.clear(recorder);
        });
        graph.attachment(pass, shadow.atlas, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
};

class WorldSkyFeature final : public IExecutableRenderFeature {
public:
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::SkyAtmosphere; }
    std::string_view name() const noexcept override { return kSampleWorldSky; }
    void attach(const RenderContext& context) override {
        sky_.load(context.deviceContext(), context.viewContext(),
                  context.renderSettings ? &context.renderSettings->sky : nullptr);
    }
    void resize(const RenderContext& context) override { sky_.resize(context.viewContext()); }
    void prepare(const SceneFrameData& frame) override { sky_.update(frame); }
    void detach(const RenderContext&) noexcept override { sky_.release(); }

    void declarePasses(RenderGraph& graph, const SceneGraphResources&,
                       const RenderContext& context, RenderGraphBlackboard& board) override {
        const auto frame = context.frameContext(board);
        const auto& resources = frame.blackboard.require(universal::resources);
        const auto* timing = frame.recording.gpuTimingEnabled ? board.find(kSampleSkyTiming) : nullptr;
        const auto pass = graph.addCommandPass(kSampleWorldSky,
            [this, target = ColorTarget(context.viewContext(), frame.recording),
             pool = timing ? *timing : VK_NULL_HANDLE](rhi::ICommandRecorder& commands) {
                target.draw(commands, &sky_, pool);
            });
        declareSceneAttachments(graph, pass, resources);
    }

private:
    SkyPass sky_;
};

void ShadowTarget::clear(rhi::ICommandRecorder& recorder) const {
    if (!*this) return;
    if (recorder.supportsDynamicRendering() && shadowFormat == VK_FORMAT_D32_SFLOAT &&
        shadowImage != VK_NULL_HANDLE && shadowImageView != VK_NULL_HANDLE) {
        rhi::ImageBarrierDesc barrier{};
        barrier.image = shadowImage;
        barrier.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        barrier.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        recorder.imageBarrier(barrier);
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = shadowImageView;
        depth.imageLayout = barrier.newLayout;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0F, 0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent = {shadowMapSize, shadowMapSize};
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
    recorder.beginRenderPass(shadowClearPass(*this));
    recorder.endRenderPass();
}

void ColorTarget::draw(rhi::ICommandRecorder& recorder, SkyPass* sky, VkQueryPool timestamps) const {
    if (timestamps != VK_NULL_HANDLE) recorder.writeTimestamp(timestamps, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    VkClearValue color{};
    color.color = {{0.025F, 0.045F, 0.065F, 1.0F}};
    VkClearValue depth{};
    depth.depthStencil = {1.0F, 0};
    VkClearValue normal{};
    normal.color = {{0.5F, 0.5F, 1.0F, 0.0F}};
    rhi::RenderPassBeginDesc pass{sceneRenderPass, sceneFramebuffer,
                                 renderExtent, {color, depth, normal}};
    if (displayMaskEnabled) pass.clearValues.push_back(sceneDisplayMaskClearValue());
    recorder.beginFullExtentPass(pass);
    if (sky) sky->draw(recorder);
    recorder.endRenderPass();
    if (timestamps != VK_NULL_HANDLE) recorder.writeTimestamp(timestamps, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
}

} // namespace

void recordSampleShadow(const RenderContext& context, rhi::ICommandRecorder& recorder) {
    ShadowTarget(context.viewContext()).clear(recorder);
}

void recordSampleColor(const RenderContext& context, rhi::ICommandRecorder& recorder, SkyPass* sky,
                       VkQueryPool timestamps) {
    ColorTarget(context.viewContext(), context).draw(recorder, sky, timestamps);
}

void registerSampleRenderFeatures(ExecutableRenderFeatureRegistry& features) {
    features.registerFactory({kSampleShadowClear, 1, {"shadow.clear"}, {}},
                             [] { return std::make_unique<ShadowClearFeature>(); });
    features.registerFactory({kSampleWorldSky, 1, {"sky.background"}, {}},
                             [] { return std::make_unique<WorldSkyFeature>(); });
}

}  // namespace azurerender
