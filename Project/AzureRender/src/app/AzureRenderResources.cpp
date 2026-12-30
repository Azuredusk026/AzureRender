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

void AzureRenderApp::createSceneTargets() {
    depthFormat_ = azurerender::RenderTargetPool::depthFormat(*rhi_, materialStencil_);
    const azurerender::RenderTargetLayout layout{
        sceneRenderExtent_, kHdrSceneColorFormat, depthFormat_, normalFormat_, materialStencil_};
    auto targets = std::make_unique<azurerender::RenderTargetPool>(
        *rhi_, gpu_.allocator(), layout, gpu_.output().images.size());
    scenePass_ = targets->prepareRasterPass(materialStencil_, scenePass_);
    sceneTargets_ = std::move(targets);
}
