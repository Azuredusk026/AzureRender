#include "app/SceneSamplingSettings.hpp"
#include "render/SceneRenderExtent.hpp"
#include "runtime/EngineSettings.hpp"
#include "rhi/QueueOwnership.hpp"
#include "AzureRenderApp.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "platform/GlfwFrontend.hpp"
#include "platform/SurfaceLifecycle.hpp"
#include "render/RenderContext.hpp"
#include "AzureRenderInternal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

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

    gpu_.sync().waitAll();
    frameExecution_.retireAll();
    releasePreparedRenderer();
    applicationFrontend_->clearViewportTextures();
    cleanupEditorViewportResources(false);
    renderExtent_ = newExtent;
    updateSceneRenderExtent();
    createEditorViewportResources();
    createSceneColorResources();
    createDepthResources();
    createNormalResources();
    createFramebuffers();
    createPostProcessFramebuffers();
    createPostProcessDescriptorSets();
    createTemporalResources();
    createMultisampleResources();
    if(sceneRenderer_){azurerender::RenderContext context;buildRenderContext(context);sceneRenderer_->onViewportResize(context);}
    applicationFrontend_->bindViewportTextures();
    azurerender::RuntimeDiagnostics::instance().print(
        "editor", "Editor viewport resources rebuilt: "
            + std::to_string(renderExtent_.width) + 'x'
            + std::to_string(renderExtent_.height));
}

void AzureRenderApp::clearRoomGlitch() {
    roomGlitchViews_.reset();
    roomGlitchView_ = 0;
    screenGlitch_.reset();
    screenNoiseTimelines_.clear();
}

void AzureRenderApp::cleanupEditorViewportResources(
    const bool destroySampler) {
    screenFrameHold_.reset();
    heldScreen_.reset();
    heldScreenReady_ = false;
    heldScreenSubmission_ = 0;
    screenGlitch_.reset();
    screenChromatic_.reset();
    screenMove_.reset();
    if (postProcessDescriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(gpu_.info().device, postProcessDescriptorPool_, nullptr);
        postProcessDescriptorPool_ = VK_NULL_HANDLE;
    }
    postProcessDescriptorSets_.clear();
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
            vkDestroyImageView(gpu_.info().device, view, nullptr);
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
    for (const auto view : depthStencilViews_) if (view) vkDestroyImageView(gpu_.info().device, view, nullptr);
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
    cleanupEditorViewportResources(true);
    for (const auto framebuffer : editorUiFramebuffers_) {
        vkDestroyFramebuffer(gpu_.info().device, framebuffer, nullptr);
    }
    editorUiFramebuffers_.clear();

    if (innerOutlinePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(gpu_.info().device, innerOutlinePipeline_, nullptr);
        innerOutlinePipeline_ = VK_NULL_HANDLE;
    }
    if (hudPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(gpu_.info().device, hudPipeline_, nullptr);
        hudPipeline_ = VK_NULL_HANDLE;
    }
    if (screenNoisePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(gpu_.info().device, screenNoisePipeline_, nullptr);
        screenNoisePipeline_ = VK_NULL_HANDLE;
    }
    if (postProcessPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(
            gpu_.info().device,
            postProcessPipelineLayout_,
            nullptr);
        postProcessPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (hudPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(
            gpu_.info().device,
            hudPipelineLayout_,
            nullptr);
        hudPipelineLayout_ = VK_NULL_HANDLE;
    }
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

void AzureRenderApp::copyBuffer(
    const VkBuffer source,
    const VkBuffer destination,
    const VkDeviceSize size) const {
    VkCommandBufferAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = frameExecution_.commandPool();
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    vkCheck(
        vkAllocateCommandBuffers(gpu_.info().device, &allocateInfo, &commandBuffer),
        "vkAllocateCommandBuffers(copy)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(vkBeginCommandBuffer(commandBuffer, &beginInfo), "vkBeginCommandBuffer(copy)");

    const VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(commandBuffer, source, destination, 1, &region);
    vkCheck(vkEndCommandBuffer(commandBuffer), "vkEndCommandBuffer(copy)");

    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    vkCheck(vkQueueSubmit(gpu_.info().graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE), "vkQueueSubmit(copy)");
    vkCheck(vkQueueWaitIdle(gpu_.info().graphicsQueue), "vkQueueWaitIdle(copy)");
    vkFreeCommandBuffers(gpu_.info().device, frameExecution_.commandPool(), 1, &commandBuffer);
}

void AzureRenderApp::transitionImageLayout(
    const VkImage image,
    const VkImageLayout oldLayout,
    const VkImageLayout newLayout,
    const std::uint32_t mipLevels) const {
    VkCommandBufferAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = frameExecution_.commandPool();
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    vkCheck(
        vkAllocateCommandBuffers(gpu_.info().device, &allocateInfo, &commandBuffer),
        "vkAllocateCommandBuffers(image transition)");

    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(
        vkBeginCommandBuffer(commandBuffer, &beginInfo),
        "vkBeginCommandBuffer(image transition)");

    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.layerCount = 1;

    VkPipelineStageFlags sourceStage = 0;
    VkPipelineStageFlags destinationStage = 0;
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED
        && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (
        oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
        && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else {
        throw std::runtime_error("Unsupported image layout transition");
    }

    vkCmdPipelineBarrier(
        commandBuffer,
        sourceStage,
        destinationStage,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);
    vkCheck(
        vkEndCommandBuffer(commandBuffer),
        "vkEndCommandBuffer(image transition)");
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    vkCheck(
        vkQueueSubmit(gpu_.info().graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE),
        "vkQueueSubmit(image transition)");
    vkCheck(vkQueueWaitIdle(gpu_.info().graphicsQueue), "vkQueueWaitIdle(image transition)");
    vkFreeCommandBuffers(gpu_.info().device, frameExecution_.commandPool(), 1, &commandBuffer);
}

void AzureRenderApp::generateMipmaps(
    const VkImage image,
    const VkFormat format,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t mipLevels) const {
    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(gpu_.info().physicalDevice, format, &formatProperties);
    if (!(formatProperties.optimalTilingFeatures
          & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        throw std::runtime_error(
            "Texture image format does not support linear blitting");
    }

    VkCommandBufferAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = frameExecution_.commandPool();
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    vkCheck(
        vkAllocateCommandBuffers(gpu_.info().device, &allocateInfo, &commandBuffer),
        "vkAllocateCommandBuffers(mipmap)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(
        vkBeginCommandBuffer(commandBuffer, &beginInfo),
        "vkBeginCommandBuffer(mipmap)");

    std::int32_t mipWidth = static_cast<std::int32_t>(width);
    std::int32_t mipHeight = static_cast<std::int32_t>(height);
    for (std::uint32_t level = 1; level < mipLevels; ++level) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.baseMipLevel = level - 1;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &barrier);

        VkImageBlit blit{};
        blit.srcOffsets[0] = {0, 0, 0};
        blit.srcOffsets[1] = {mipWidth, mipHeight, 1};
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = level - 1;
        blit.srcSubresource.baseArrayLayer = 0;
        blit.srcSubresource.layerCount = 1;
        blit.dstOffsets[0] = {0, 0, 0};
        blit.dstOffsets[1] = {
            mipWidth > 1 ? mipWidth / 2 : 1,
            mipHeight > 1 ? mipHeight / 2 : 1,
            1};
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = level;
        blit.dstSubresource.baseArrayLayer = 0;
        blit.dstSubresource.layerCount = 1;
        vkCmdBlitImage(
            commandBuffer,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &blit,
            VK_FILTER_LINEAR);

        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &barrier);
        if (mipWidth > 1) {
            mipWidth /= 2;
        }
        if (mipHeight > 1) {
            mipHeight /= 2;
        }
    }

    VkImageMemoryBarrier lastBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    lastBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lastBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lastBarrier.image = image;
    lastBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    lastBarrier.subresourceRange.baseMipLevel = mipLevels - 1;
    lastBarrier.subresourceRange.levelCount = 1;
    lastBarrier.subresourceRange.layerCount = 1;
    lastBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    lastBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    lastBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    lastBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(
        commandBuffer,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &lastBarrier);

    vkCheck(vkEndCommandBuffer(commandBuffer), "vkEndCommandBuffer(mipmap)");
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    vkCheck(
        vkQueueSubmit(gpu_.info().graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE),
        "vkQueueSubmit(mipmap)");
    vkCheck(vkQueueWaitIdle(gpu_.info().graphicsQueue), "vkQueueWaitIdle(mipmap)");
    vkFreeCommandBuffers(gpu_.info().device, frameExecution_.commandPool(), 1, &commandBuffer);
}

void AzureRenderApp::copyBufferToImage(
    const VkBuffer source,
    const VkImage destination,
    const std::uint32_t width,
    const std::uint32_t height) const {
    VkCommandBufferAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = frameExecution_.commandPool();
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = 1;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    vkCheck(
        vkAllocateCommandBuffers(gpu_.info().device, &allocateInfo, &commandBuffer),
        "vkAllocateCommandBuffers(image copy)");

    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkCheck(vkBeginCommandBuffer(commandBuffer, &beginInfo), "vkBeginCommandBuffer(image copy)");
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(
        commandBuffer,
        source,
        destination,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region);
    vkCheck(vkEndCommandBuffer(commandBuffer), "vkEndCommandBuffer(image copy)");
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    vkCheck(
        vkQueueSubmit(gpu_.info().graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE),
        "vkQueueSubmit(image copy)");
    vkCheck(vkQueueWaitIdle(gpu_.info().graphicsQueue), "vkQueueWaitIdle(image copy)");
    vkFreeCommandBuffers(gpu_.info().device, frameExecution_.commandPool(), 1, &commandBuffer);
}

VkImageView AzureRenderApp::createImageView(
    const VkImage image,
    const VkFormat format,
    const VkImageAspectFlags aspect,
    const std::uint32_t mipLevels) const {
    VkImageViewCreateInfo createInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    createInfo.image = image;
    createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    createInfo.format = format;
    createInfo.subresourceRange.aspectMask = aspect;
    createInfo.subresourceRange.levelCount = std::max(mipLevels, 1U);
    createInfo.subresourceRange.layerCount = 1;

    VkImageView imageView = VK_NULL_HANDLE;
    vkCheck(vkCreateImageView(gpu_.info().device, &createInfo, nullptr, &imageView), "vkCreateImageView");
    return imageView;
}

std::vector<char> AzureRenderApp::readBinaryFile(const std::string& path) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::ate | std::ios::binary);
    if (!file) {
        throw std::runtime_error("Unable to open shader: " + path);
    }
    const auto fileSize = static_cast<std::size_t>(file.tellg());
    std::vector<char> buffer(fileSize);
    file.seekg(0);
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    return buffer;
}

VkShaderModule AzureRenderApp::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo createInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    VkShaderModule shaderModule = VK_NULL_HANDLE;
    vkCheck(
        vkCreateShaderModule(gpu_.info().device, &createInfo, nullptr, &shaderModule),
        "vkCreateShaderModule");
    return shaderModule;
}

void AzureRenderApp::framebufferResizeCallback(GLFWwindow* window, int, int) {
    auto* application = static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(window));
    application->framebufferResized_ = true;
}

void AzureRenderApp::updateSceneRenderExtent() {
    const auto* samplingRuntime = activeRuntime();
    const auto settings = azurerender::resolveSceneSamplingSettings(
        engineSettings_, renderSettings_, samplingRuntime ? &samplingRuntime->world() : nullptr);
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
    if (!runOptions_.gpuTimingEnabled) {
        return;
    }
    timestampQueryPools_.resize(kMaxFramesInFlight);
    VkQueryPoolCreateInfo createInfo{
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    createInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    createInfo.queryCount = kTimestampQueryCount+(runOptions_.gpuPassTimingEnabled?2*kMaximumTimedPasses:0);
    for (VkQueryPool& pool : timestampQueryPools_) {
        vkCheck(
            vkCreateQueryPool(gpu_.info().device, &createInfo, nullptr, &pool),
            "vkCreateQueryPool(timestamp)");
    }
}
