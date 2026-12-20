#include "AzureRenderApp.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace azurerender::internal;

void AzureRenderApp::createEditorViewportResources() {
    if (!editorUiEnabled_) {
        return;
    }
    editorViewportImages_.resize(gpu_.output().images.size());
    editorViewportImageViews_.resize(gpu_.output().images.size());
    for (std::size_t index = 0; index < gpu_.output().images.size(); ++index) {
        editorViewportImages_[index] = gpu_.allocator().createImage2D(
            renderExtent_.width,
            renderExtent_.height,
            gpu_.output().format,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        editorViewportImageViews_[index] = rhi_->createImageView(
            editorViewportImages_[index].image,
            gpu_.output().format,
            VK_IMAGE_ASPECT_COLOR_BIT, 1);
    }

    if (editorViewportSampler_ == VK_NULL_HANDLE) {
        VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.maxLod = 1.0F;
        vkCheck(
            vkCreateSampler(
                gpu_.info().device, &samplerInfo, nullptr, &editorViewportSampler_),
            "vkCreateSampler(editor viewport)");
    }
}

void AzureRenderApp::createSceneColorResources() {
    sceneColorImages_.resize(gpu_.output().images.size());
    sceneColorImageViews_.resize(gpu_.output().images.size());

    for (std::size_t index = 0; index < gpu_.output().images.size(); ++index) {
        sceneColorImages_[index] = gpu_.allocator().createImage2D(
            sceneRenderExtent_.width,
            sceneRenderExtent_.height,
            kHdrSceneColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        sceneColorImageViews_[index] = rhi_->createImageView(
            sceneColorImages_[index].image,
            kHdrSceneColorFormat,
            VK_IMAGE_ASPECT_COLOR_BIT, 1);
    }
}

void AzureRenderApp::createDepthResources() {
    depthFormat_ = findDepthFormat(materialStencil_);
    depthImages_.resize(gpu_.output().images.size());
    depthImageViews_.resize(gpu_.output().images.size());
    if (materialStencil_) depthStencilViews_.resize(gpu_.output().images.size());

    for (std::size_t index = 0; index < gpu_.output().images.size(); ++index) {
        depthImages_[index] = gpu_.allocator().createImage2D(
            sceneRenderExtent_.width,
            sceneRenderExtent_.height,
            depthFormat_,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                | VK_IMAGE_USAGE_SAMPLED_BIT);
        depthImageViews_[index] = rhi_->createImageView(
            depthImages_[index].image, depthFormat_, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
        if (materialStencil_)
            depthStencilViews_[index] = rhi_->createImageView(depthImages_[index].image, depthFormat_,
                VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 1);
    }
}

void AzureRenderApp::createNormalResources() {
    normalImages_.resize(gpu_.output().images.size());
    normalImageViews_.resize(gpu_.output().images.size());
    displayMaskImages_.resize(gpu_.output().images.size());
    displayMaskImageViews_.resize(gpu_.output().images.size());
    for (std::size_t index = 0; index < gpu_.output().images.size(); ++index) {
        normalImages_[index] = gpu_.allocator().createImage2D(
            sceneRenderExtent_.width,
            sceneRenderExtent_.height,
            normalFormat_,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT
                | VK_IMAGE_USAGE_SAMPLED_BIT);
        normalImageViews_[index] = rhi_->createImageView(
            normalImages_[index].image,
            normalFormat_,
            VK_IMAGE_ASPECT_COLOR_BIT, 1);
        displayMaskImages_[index]=gpu_.allocator().createImage2D(sceneRenderExtent_.width,sceneRenderExtent_.height,
            VK_FORMAT_R8_UNORM,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
        displayMaskImageViews_[index] = rhi_->createImageView(
            displayMaskImages_[index].image, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    }
}

void AzureRenderApp::createShadowResources() {
    shadowFormat_ = findDepthFormat();
    shadowImage_ = gpu_.allocator().createImage2D(
        mainLightShadow_.storageSize(),
        mainLightShadow_.storageSize(),
        shadowFormat_,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
            | VK_IMAGE_USAGE_SAMPLED_BIT);
    shadowImageView_ = rhi_->createImageView(
        shadowImage_.image,
        shadowFormat_,
        VK_IMAGE_ASPECT_DEPTH_BIT, 1);

    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    samplerInfo.maxLod = 1.0F;
    vkCheck(
        vkCreateSampler(gpu_.info().device, &samplerInfo, nullptr, &shadowSampler_),
        "vkCreateSampler(shadow)");

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = shadowFormat_;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout =
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthReference{};
    depthReference.attachment = 0;
    depthReference.layout =
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depthReference;

    std::array<VkSubpassDependency, 2> dependencies{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    // The atlas is shared across frame slots. Bounds compute and arbitrary
    // fragment samples can read a different texel from the next depth write.
    constexpr VkPipelineStageFlags tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependencies[0].srcStageMask = readers | tests;
    dependencies[0].dstStageMask = tests;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = tests;
    dependencies[1].dstStageMask = readers;
    dependencies[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo renderPassInfo{
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    renderPassInfo.attachmentCount = 1;
    renderPassInfo.pAttachments = &depthAttachment;
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount =
        static_cast<std::uint32_t>(dependencies.size());
    renderPassInfo.pDependencies = dependencies.data();
    vkCheck(
        vkCreateRenderPass(
            gpu_.info().device,
            &renderPassInfo,
            nullptr,
            &shadowRenderPass_),
        "vkCreateRenderPass(shadow)");

    VkFramebufferCreateInfo framebufferInfo{
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebufferInfo.renderPass = shadowRenderPass_;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &shadowImageView_;
    framebufferInfo.width = mainLightShadow_.storageSize();
    framebufferInfo.height = mainLightShadow_.storageSize();
    framebufferInfo.layers = 1;
    vkCheck(
        vkCreateFramebuffer(
            gpu_.info().device,
            &framebufferInfo,
            nullptr,
            &shadowFramebuffer_),
        "vkCreateFramebuffer(shadow)");
}
