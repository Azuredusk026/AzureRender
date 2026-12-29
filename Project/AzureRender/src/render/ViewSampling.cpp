#include "render/ViewSampling.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {

void ViewSampling::prepareTemporal(const RenderTargetPool& pool, RenderContext& context,
                                   bool requested, bool supportsMotion) {
    temporalRequested_ = requested;
    temporalFallback_.clear();
    temporal_.reset();
    context.motionOutput = nullptr;
    if (!requested) return;
    try {
        if (!supportsMotion) throw std::runtime_error("Renderer does not provide motion vectors");
        const auto limit = context.descriptorLimits.maxPerStageDescriptorStorageBuffers;
        if (limit && limit < 6) throw std::runtime_error("Temporal geometry requires six vertex storage bindings");
        // The reconstruction owns motion and checks the total per-pixel budget
        // before allocation. The scene borrows the exact same motion target.
        temporal_ = pool.temporal(context.shaderDirectory);
        context.motionOutput = motion();
    } catch (const std::exception& error) {
        temporalFallback_ = error.what();
    }
}

void ViewSampling::bindSource(RenderContext& context, const ViewSamplePolicy& policy, SceneMultisampling* samples) {
    context.rasterizationSamples = samples ? samples->samples() : VK_SAMPLE_COUNT_1_BIT;
    context.msaaSharedLighting = samples && policy.sharedLighting;
    context.snapshotAttachments.reset();
    context.sceneRenderPass = policy.scenePass;
    context.scenePassDescription = policy.description;
    if (!samples) return;
    if (policy.reuseAttachments) context.snapshotAttachments = samples->snapshotAttachments();
    context.sceneRenderPass = samples->renderPass();
    context.scenePassDescription = policy.requiresStencil ? samples->sourceDescription() : nullptr;
    // Single-sample destinations only belong to the resolve pass.
    context.sceneDepthImage = VK_NULL_HANDLE;
    context.sceneDepthView = context.sceneDepthAttachmentView = VK_NULL_HANDLE;
    context.sceneColorImages = {};
    context.sceneColorViews = {};
    context.sceneFramebuffer = samples->framebuffer(context.currentFrame);
}

void ViewSampling::bind(RenderContext& context, const ViewSamplePolicy& policy) const {
    bindSource(context, policy, multisample());
    context.motionOutput = motion();
}

void ViewSampling::prepareRaster(const RenderTargetPool& pool, RenderContext& context,
                                  const ViewSamplePolicy& policy, bool supportsMultisample,
                                  const PassLease& previous) {
    const bool wanted = context.renderSettings && context.renderSettings->antiAliasing == 4 && supportsMultisample;
    if (wanted && !samples_ && allocationError_.empty()) {
        try {
            samples_ = pool.multisample(context, policy.samples, policy.allowStencil, previous);
        } catch (const std::exception& error) {
            allocationError_ = error.what();
        }
    }
    bindSource(context, policy, wanted ? samples_.get() : nullptr);
}

void ViewSampling::publish(const RenderContext& context, bool supportsMultisample) {
    multisampleRequested_ = context.renderSettings && context.renderSettings->antiAliasing == 4;
    enabled_ = samples_ && context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
    multisampleFallback_.clear();
    if (multisampleRequested_ && !enabled_)
        multisampleFallback_ = supportsMultisample ? allocationError_ : "Renderer does not provide multisample shading";
}

void ViewSampling::reset() noexcept {
    *this = {};
}
} // namespace azurerender
