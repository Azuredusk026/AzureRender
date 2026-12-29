#include "AzureRenderApp.hpp"
#include "foundation/SettingRegistry.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "resources/BinaryFile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace azurerender::internal;


void AzureRenderApp::createPostProcessDescriptorSetLayout() {
    postProcessDescriptorSetLayout_ = azurerender::DisplayBindings::createLayout(*rhi_);
    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 1.0F;
    vkCheck(
        vkCreateSampler(
            gpu_.info().device,
            &samplerInfo,
            nullptr,
            &screenAttachmentSampler_),
        "vkCreateSampler(screen attachments)");
}




void AzureRenderApp::createBloomPyramid() {
    bloomFallback_.clear();
    bloomAppliedLevels_ = 0;
    bloomSpread_ = 0;
    if (!engineSettings_) return;
    const unsigned levels = engineSettings_->get("render.bloomPyramidLevels").get<unsigned>();
    if (!levels) return;
    if (!gpu_.info().computeShaderSupported || !gpu_.info().rgba16fStorageImageSupported) {
        bloomFallback_ = "compute-format";
        return;
    }
    const auto budget = engineSettings_->get("render.bloomBudgetMiB").get<unsigned>() * 1024ULL * 1024ULL;
    const auto spread = engineSettings_->get("render.bloomSpread").get<float>();
    try {
        const auto code = azurerender::readBinaryFile((resourceLocator_.shaderDirectory() / "bloom_downsample.comp.spv").u8string());
        bloomPyramid_ = std::make_unique<azurerender::BloomPyramid>(
            *rhi_, sceneRenderExtent_, levels, budget, sceneTargets_->colorViews(), code,
            engineSettings_->get("render.bloomWide").get<bool>());
        bloomSpread_ = static_cast<unsigned>(spread * 255.F + .5F);
    } catch (const std::exception& e) {
        bloomFallback_ = e.what();
        azurerender::RuntimeDiagnostics::instance().info("render", "Bloom pyramid unavailable: " + bloomFallback_);
    }
}

void AzureRenderApp::createPostProcessDescriptorSets() {
    createBloomPyramid();
    displayBindings_ = std::make_unique<azurerender::DisplayBindings>(
        *rhi_, postProcessDescriptorSetLayout_, static_cast<std::uint32_t>(kMaxFramesInFlight));
}
