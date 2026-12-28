#include "render/ScreenEffectGpu.hpp"

#include "render/ScreenEffectTexture.hpp"
#include "render/FullscreenTriangle.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender {

ScreenEffectGpu::ScreenEffectGpu(rhi::IRhi& backend, VkRenderPass target, VkFormat format, VkExtent2D extent,
                                std::uint32_t frames, VkSampler screenSampler, const std::filesystem::path& shader,
                                std::initializer_list<ScreenEffectTexture> textures, InputMode mode)
    : backend_(backend), textures_(backend.allocator(), backend), screenSampler_(screenSampler), inputs_(frames) {
    try {
        std::vector<SampledTextureBinding> boundTextures;
        for (const auto& texture : textures) {
            paths_.push_back(texture.path);
            boundTextures.push_back(loadScreenEffectTexture(backend_, textures_, texture.path, texture.extent,
                texture.filter, texture.format, texture.clampUv));
        }
        textures_.seal();
        constexpr auto sampler = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        constexpr auto stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        const bool additive = mode == InputMode::AdditiveTextures;
        const auto bindingCount = static_cast<std::uint32_t>(boundTextures.size()) + (additive ? 0U : 1U);
        if (!bindingCount) throw std::invalid_argument("A texture-only overlay requires a texture");
        std::vector<rhi::DescriptorBindingDesc> bindings;
        for (std::uint32_t binding = 0; binding < bindingCount; ++binding)
            bindings.push_back({binding, sampler, 1, stage});
        descriptors_ = backend_.createDescriptorSetLayout(bindings);
        pool_ = backend_.createDescriptorPool({{{sampler, frames * bindingCount}}, frames});
        const auto sets = backend_.allocateDescriptorSets(pool_, descriptors_, frames);
        for (std::uint32_t i = 0; i < frames; ++i) {
            auto& input = inputs_[i];
            input.set = sets[i];
            for (std::uint32_t binding = 0; binding < boundTextures.size(); ++binding) {
                const auto& texture = boundTextures[binding];
                backend_.writeDescriptorImage({input.set, binding, sampler, texture.view, texture.sampler});
            }
            if (mode == InputMode::CaptureDisplay) {
                input.image = backend_.allocator().createImage2D(extent.width, extent.height, format,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
                input.view = backend_.createImageView(input.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
                bindInput(i,input.view);
            }
        }
        constexpr rhi::PushConstantRangeDesc range{stage, 12 * sizeof(float)};
        layout_ = backend_.createPipelineLayout(descriptors_, &range);
        const FullscreenTriangle triangle(backend_, shader.parent_path());
        auto desc = triangle.target(layout_, target);
        desc.alphaBlend = mode != InputMode::CaptureDisplay;
        if (additive) desc.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
        pipeline_ = triangle.create(shader.filename(), desc);
    } catch (...) {
        release();
        throw;
    }
}

ScreenEffectGpu::~ScreenEffectGpu() { release(); }

void ScreenEffectGpu::release() noexcept {
    if (pipeline_) backend_.destroyPipeline(pipeline_);
    if (layout_) backend_.destroyPipelineLayout(layout_);
    if (pool_) backend_.destroyDescriptorPool(pool_);
    if (descriptors_) backend_.destroyDescriptorSetLayout(descriptors_);
    for (auto& input : inputs_) {
        if (input.view) backend_.destroyImageView(input.view);
        backend_.allocator().destroyImage(input.image);
    }
}

bool ScreenEffectGpu::matches(std::initializer_list<ScreenEffectTexture> textures) const noexcept {
    return std::equal(paths_.begin(), paths_.end(), textures.begin(), textures.end(),
                      [](const auto& path, const auto& texture) { return path == texture.path; });
}

VkImage ScreenEffectGpu::inputImage(std::uint32_t frame) const {
    return inputs_.at(frame).image.image;
}

void ScreenEffectGpu::bindInput(std::uint32_t frame, VkImageView image) {
    backend_.writeDescriptorImage({inputs_.at(frame).set, static_cast<std::uint32_t>(paths_.size()),
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, image, screenSampler_});
}

void ScreenEffectGpu::record(rhi::ICommandRecorder& commands, std::uint32_t frame,
                             const std::array<float, 12>& parameters) const {
    commands.bindPipeline(pipeline_);
    commands.bindDescriptorSet(layout_, inputs_.at(frame).set);
    commands.pushConstants(layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, parameters.data(), sizeof(parameters));
    commands.draw(3);
}

} // namespace azurerender
