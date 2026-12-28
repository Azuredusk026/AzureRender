#include "app/SceneSamplingSettings.hpp"
#include "render/SceneRenderExtent.hpp"
#include "runtime/EngineSettings.hpp"
#include "AzureRenderApp.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "platform/GlfwFrontend.hpp"
#include "platform/SurfaceLifecycle.hpp"
#include "render/RenderContext.hpp"
#include "AzureRenderInternal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <string>

using namespace azurerender::internal;

bool AzureRenderApp::recreateSwapchain() {
    const auto waitStart=frontend_->timeSeconds();
    bool suspended=false;
    const auto drawable=azurerender::waitForDrawableSurface(*frontend_,[this,&suspended] {
        suspended=true;
        captureReplay_.pump(gameplayFrame_);
        return applicationFrontend_->pollSuspended();
    });
    if(suspended) {
        const auto pausedSeconds=std::max(0.0,frontend_->timeSeconds()-waitStart);
        lastRotationTime_+=pausedSeconds;
        pausedTimeOffset_+=pausedSeconds;
    }
    if(!drawable)return false;

    applicationFrontend_->beforeSurfaceWait();
    vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(swapchain recreate)");
    frameExecution_.retireAll(true);
    drainGpuTimings();
    releasePreparedRenderer();
    applicationFrontend_->releaseSurfaceViews();
    const auto previousFormat = gpu_.output().format;
    cleanupSwapchain();
    createSwapchain();
    createEditorViewportResources();
    createSceneColorResources();
    createDepthResources();
    createNormalResources();
    createRenderPass();
    createPostProcessRenderPass();
    if (gameUiRenderer_ && previousFormat != gpu_.output().format) {
        gameUiRenderer_->recreatePipeline(postProcessRenderPass_, resourceLocator_.shaderDirectory());
    }
    createEditorUiRenderPass();
    createGraphicsPipeline();
    createFramebuffers();
    createPostProcessFramebuffers();
    createEditorUiFramebuffers();
    createPostProcessDescriptorSets();
    createTemporalResources();
    createMultisampleResources();
    if (sceneRenderer_ != nullptr) {
        azurerender::RenderContext sceneContext;
        buildRenderContext(sceneContext);
        sceneRenderer_->onSwapchainRecreate(sceneContext);
    }
    initEditorUi();
    azurerender::RuntimeDiagnostics::instance().print(
        "surface", "Swapchain recreated: " + std::to_string(gpu_.output().extent.width)
            + "x" + std::to_string(gpu_.output().extent.height));
    return true;
}

void AzureRenderApp::recreateEditorViewportResources() {
    if (!editorUiEnabled_
        || requestedEditorViewportExtent_.width == 0
        || requestedEditorViewportExtent_.height == 0) {
        return;
    }

    const auto fixed=applicationFrontend_->fixedViewportExtent();
    const VkExtent2D newExtent=fixed.width && fixed.height ? fixed : VkExtent2D{
        std::clamp(
            requestedEditorViewportExtent_.width,
            std::min(64U, gpu_.output().extent.width),
            gpu_.output().extent.width),
        std::clamp(
            requestedEditorViewportExtent_.height,
            std::min(64U, gpu_.output().extent.height),
            gpu_.output().extent.height),
    };
    if (newExtent.width == renderExtent_.width
        && newExtent.height == renderExtent_.height) {
        return;
    }

    rebuildViewportTargets(newExtent, false);
    azurerender::RuntimeDiagnostics::instance().print(
        "editor", "Editor viewport resources rebuilt: "
            + std::to_string(renderExtent_.width) + 'x'
            + std::to_string(renderExtent_.height));
}

void AzureRenderApp::rebuildViewportTargets(VkExtent2D view, bool scaleOnly) {
    const auto start = std::chrono::steady_clock::now();
    gpu_.sync().waitAll();
    frameExecution_.retireAll();
    drainGpuTimings();
    releasePreparedRenderer();
    const bool wasMultisampled = sceneMultisampling_ != nullptr;
    const auto previous = scaleOnly && sceneMultisampling_ ? sceneMultisampling_->sourcePassLease() : nullptr;
    if (scaleOnly) screenBlackout_.reset();
    applicationFrontend_->clearViewportTextures();
    cleanupEditorViewportResources(false);
    renderExtent_ = view;
    updateSceneRenderExtent();
    createEditorViewportResources();
    createSceneColorResources();
    createDepthResources();
    createNormalResources();
    createFramebuffers();
    createPostProcessFramebuffers();
    createPostProcessDescriptorSets();
    createTemporalResources();
    createMultisampleResources(previous);
    // A changed sample count or an allocation fallback needs fresh pipelines.
    // Compare the owning pass, not a potentially recycled native handle.
    const bool samePass = sceneMultisampling_ ? previous == sceneMultisampling_->sourcePassLease()
                                              : !wasMultisampled;
    if (sceneRenderer_) {
        azurerender::RenderContext context;
        buildRenderContext(context);
        if (samePass) sceneRenderer_->onViewportResize(context);
        else sceneRenderer_->onSwapchainRecreate(context);
    }
    applicationFrontend_->bindViewportTextures();
    if (scaleOnly) {
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Scene scale targets rebuilt: output=" + std::to_string(view.width) + "x" +
                          std::to_string(view.height) + " raster=" + std::to_string(sceneRenderExtent_.width) +
                          "x" + std::to_string(sceneRenderExtent_.height) + " retainedPass=" +
                          std::to_string(samePass) + " ms=" + std::to_string(elapsed.count()));
    }
}

void AzureRenderApp::clearRoomGlitch() {
    roomGlitchViews_.reset();
    roomGlitchView_ = 0;
    screenGlitch_.reset();
    screenEffects_.reset();
}

void AzureRenderApp::cleanupEditorViewportResources(
    const bool destroySampler) {
    screenLens_.reset();
    layered2D_.reset();
    screenFrameHold_.reset();
    heldScreen_.reset();
    heldScreenReady_ = false;
    heldScreenSubmission_ = 0;
    screenGlitch_.reset();
    screenChromatic_.reset();
    screenMove_.reset();
    screenSignal_.reset();
    if (postProcessDescriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(gpu_.info().device, postProcessDescriptorPool_, nullptr);
        postProcessDescriptorPool_ = VK_NULL_HANDLE;
    }
    postProcessDescriptorSets_.clear();
    bloomPyramid_.reset();
    colorGradingLut_.reset();colorGradingLutKey_.clear();
    for(auto& buffer:groundGridUniforms_)gpu_.allocator().destroyBuffer(buffer);
    groundGridUniforms_.clear();

    for (const auto framebuffer : swapchainFramebuffers_) {
        vkDestroyFramebuffer(gpu_.info().device, framebuffer, nullptr);
    }
    swapchainFramebuffers_.clear();
    for (const auto framebuffer : postProcessFramebuffers_) {
        vkDestroyFramebuffer(gpu_.info().device, framebuffer, nullptr);
    }
    postProcessFramebuffers_.clear();
    spatialAntiAliasing_.clear();
    temporalReconstruction_.reset();
    sharedMotion_.reset();
    sceneMultisampling_ = nullptr;
    multisampleTargets_.reset();
    multisampleAllocationError_.clear();
    multisampleFallback_.clear();
    multisampleRequested_ = false;

    const auto destroyImages = [this](
                                   auto& views,
                                   auto& images) {
        for (const auto view : views) {
            if (view) rhi_->destroyImageView(view);
        }
        for (auto& image : images) {
            gpu_.allocator().destroyImage(image);
        }
        views.clear();
        images.clear();
    };
    destroyImages(
        editorViewportImageViews_,
        editorViewportImages_);
    destroyImages(
        sceneColorImageViews_,
        sceneColorImages_);
    for (const auto view : depthStencilViews_) if (view) rhi_->destroyImageView(view);
    depthStencilViews_.clear();
    destroyImages(depthImageViews_, depthImages_);
    destroyImages(normalImageViews_, normalImages_);
    destroyImages(displayMaskImageViews_,displayMaskImages_);

    if (destroySampler && editorViewportSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(gpu_.info().device, editorViewportSampler_, nullptr);
        editorViewportSampler_ = VK_NULL_HANDLE;
    }
}

void AzureRenderApp::cleanupSwapchain() {
    screenBlackout_.reset();
    displayPipelines_.reset();
    cleanupEditorViewportResources(true);
    for (const auto framebuffer : editorUiFramebuffers_) {
        vkDestroyFramebuffer(gpu_.info().device, framebuffer, nullptr);
    }
    editorUiFramebuffers_.clear();

    if (renderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(gpu_.info().device, renderPass_, nullptr);
        renderPass_ = VK_NULL_HANDLE;
    }
    if (postProcessRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(
            gpu_.info().device,
            postProcessRenderPass_,
            nullptr);
        postProcessRenderPass_ = VK_NULL_HANDLE;
    }
    if (editorUiRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(gpu_.info().device, editorUiRenderPass_, nullptr);
        editorUiRenderPass_ = VK_NULL_HANDLE;
    }
    gpu_.releaseOutput();
}

VkFormat AzureRenderApp::findDepthFormat(bool stencil) const {
    constexpr std::array candidates = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT,
    };
    for (const VkFormat format : candidates) {
        if (stencil && format == VK_FORMAT_D32_SFLOAT) continue;
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(gpu_.info().physicalDevice, format, &properties);
        constexpr VkFormatFeatureFlags requiredFeatures =
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
            | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((properties.optimalTilingFeatures & requiredFeatures)
            == requiredFeatures) {
            return format;
        }
    }
    throw std::runtime_error(stencil ? "No supported material stencil target format was found"
                                     : "No supported depth buffer format was found");
}

void AzureRenderApp::framebufferResizeCallback(GLFWwindow* window, int, int) {
    auto* application = static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(window));
    application->framebufferResized_ = true;
}

void AzureRenderApp::updateSceneRenderExtent() {
    const auto* samplingRuntime = activeRuntime();
    auto settings = azurerender::resolveSceneSamplingSettings(
        engineSettings_, renderSettings_, samplingRuntime ? &samplingRuntime->world() : nullptr);
    applicationFrontend_->applyAllocationPreview(settings);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu_.info().physicalDevice, &properties);
    const auto physical = azurerender::resolveSceneRenderExtent(
        renderExtent_.width, renderExtent_.height, settings, properties.limits.maxImageDimension2D);
    sceneRenderExtent_ = {physical.width, physical.height};
    effectiveRenderSettings_.scalePercent = settings.scalePercent;
}

void AzureRenderApp::createSwapchain() {
    gpu_.createOutput(*frontend_, gpu_.usesWindowSurface() && effectiveVsync());
    const auto extent = gpu_.output().extent;
    if (!gpu_.usesWindowSurface()) {
        renderExtent_ = extent;
        updateSceneRenderExtent();
        return;
    }
    const auto fixed=applicationFrontend_->fixedViewportExtent();
    if (editorUiEnabled_ && fixed.width && fixed.height) {
        renderExtent_=fixed;
    } else if (editorUiEnabled_
        && requestedEditorViewportExtent_.width > 0
        && requestedEditorViewportExtent_.height > 0) {
        renderExtent_.width = std::clamp(
            requestedEditorViewportExtent_.width,
            std::min(64U, extent.width),
            extent.width);
        renderExtent_.height = std::clamp(
            requestedEditorViewportExtent_.height,
            std::min(64U, extent.height),
            extent.height);
    } else {
        renderExtent_ = extent;
    }
    updateSceneRenderExtent();
    if (editorUiEnabled_) {
        azurerender::RuntimeDiagnostics::instance().print(
            "editor",
            "Editor viewport render extent: "
                + std::to_string(renderExtent_.width) + 'x'
                + std::to_string(renderExtent_.height));
    }
}

void AzureRenderApp::createTimestampQueryPools() {
    if ((!runOptions_.gpuTimingEnabled && !graphCapture_) || !timestampQueryPools_.empty() ||
        !gpu_.info().timestampValidBits) {
        return;
    }
    timestampQueryPools_.resize(kMaxFramesInFlight);
    VkQueryPoolCreateInfo createInfo{
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    createInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    const bool passes = runOptions_.gpuPassTimingEnabled || applicationFrontend_->hasDocumentSession();
    createInfo.queryCount = kTimestampQueryCount + (passes ? 2 * kMaximumTimedPasses : 0);
    for (VkQueryPool& pool : timestampQueryPools_) {
        vkCheck(
            vkCreateQueryPool(gpu_.info().device, &createInfo, nullptr, &pool),
            "vkCreateQueryPool(timestamp)");
    }
}
