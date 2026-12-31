#include "render/BloomPyramid.hpp"
#include "render/ComputePass.hpp"
#include "render/reload/ComputeProgram.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace azurerender {
namespace {
constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
struct Parameters {
    float threshold;
    std::uint32_t extractBright;
};
static_assert(sizeof(Parameters) == 8);

// Bit 1 selects peak weighting during extraction and the wide kernel
// during reduction. Build the two words independently for each view.
std::uint32_t extractionFlags(BloomExtraction signal, bool wide, float knee) {
    const auto perChannel = 1U | (static_cast<unsigned>(knee * 255.F + .5F) << 8U);
    switch (signal) {
    case BloomExtraction::FilterDefault: return perChannel | (wide ? 2U : 0U);
    case BloomExtraction::PerChannel: return perChannel;
    case BloomExtraction::Peak: return perChannel | 2U;
    }
    throw std::invalid_argument("Unknown bloom extraction signal");
}

std::uint32_t reductionFlags(BloomReduction mode) {
    switch (mode) {
    case BloomReduction::Spatial: return 0U;
    case BloomReduction::Karis: return 4U;
    }
    throw std::invalid_argument("Unknown bloom reduction mode");
}
} // namespace

VkExtent2D BloomLayout::extent(unsigned level) const {
    if (level >= levels || level >= maxLevels) throw std::out_of_range("Invalid bloom level");
    return {base.width >> level, base.height >> level};
}

BloomLayout bloomLayout(VkExtent2D source, unsigned requested, unsigned frames) {
    if (!source.width || !source.height || source.width > 8192 || source.height > 8192 ||
        !requested || requested > BloomLayout::maxLevels || !frames || frames > 8)
        throw std::invalid_argument("Invalid bloom dimensions, level count or source views");
    unsigned levels = 1;
    const auto shortest = std::min(source.width, source.height);
    while (levels < requested && (2U << levels) <= shortest) ++levels;
    const auto half = [alignment = 1U << levels](unsigned side) {
        return ((side + alignment - 1U) / alignment) * (alignment / 2U);
    };
    BloomLayout result{source, {half(source.width), half(source.height)}, levels};
    for (unsigned i = 0; i < levels; ++i) {
        const auto size = result.extent(i);
        result.bytes += VkDeviceSize(size.width) * size.height * frames * 8;
    }
    return result;
}

float bloomLevelSpread(float scatter, unsigned levels, bool wide) {
    if (!(scatter >= 0 && scatter <= 1) || levels > BloomLayout::maxLevels)
        throw std::invalid_argument("Invalid bloom spread or level count");
    if (!wide || levels <= 2) return scatter;
    return std::pow(scatter, 1.F / static_cast<float>(levels - 1));
}

BloomPyramid::BloomPyramid(rhi::IRhi& backend, VkExtent2D source, unsigned requested,
                           VkDeviceSize budget, const std::vector<VkImageView>& sources,
                           const std::vector<char>& code, bool wide)
    : backend_(backend), layout_(bloomLayout(source, requested, static_cast<unsigned>(sources.size()))), wide_(wide) {
    if (sources.size() > 8 || std::find(sources.begin(), sources.end(), VK_NULL_HANDLE) != sources.end())
        throw std::invalid_argument("Missing bloom source view");
    if (layout_.bytes > budget || !budget || budget > 512ULL * 1024 * 1024)
        throw std::runtime_error("Bloom pyramid exceeds view budget");
    if (!backend.supportsStorageImage(format) || !backend.supportsSampledImage(format, true) ||
        !(backend.imageSampleCounts(format, usage) & VK_SAMPLE_COUNT_1_BIT))
        throw std::runtime_error("Filtered storage HDR bloom format unavailable");
    requireComputeShaderHeader(code, "Expected a bounded bloom compute program");
    try {
        rhi::SamplerDesc sampler;
        sampler.filter = VK_FILTER_LINEAR;
        sampler.addressU = sampler.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.maxLod = float(layout_.levels - 1U);
        sampler.mipmapLinear = false;
        linear_ = backend.createSampler(sampler);
        descriptors_ = backend.createDescriptorSetLayout({
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT}});
        const auto count = static_cast<unsigned>(sources.size()) * layout_.levels;
        rhi::DescriptorPoolDesc desc;
        desc.maxSets = count;
        desc.sizes = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, count}};
        pool_ = backend.createDescriptorPool(desc);
        const auto sets = backend.allocateDescriptorSets(pool_, descriptors_, count);
        const rhi::PushConstantRangeDesc range{VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Parameters)};
        layoutHandle_ = backend.createPipelineLayout(descriptors_, &range);
        pipeline_ = std::make_unique<ComputeProgram>(backend, layoutHandle_, code, rhi::ShaderSpecialization{{0, 1}});
        slots_.resize(sources.size());
        auto& allocator = backend.allocator();
        const auto prior = allocator.statistics().liveImageBytes;
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            auto& slot = slots_[i];
            slot.source = sources[i];
            slot.image = allocator.createImage2D(layout_.base.width, layout_.base.height, format, usage, layout_.levels);
            allocated_ = allocator.statistics().liveImageBytes - prior;
            if (allocated_ > budget) throw std::runtime_error("Bloom allocation exceeds view budget");
            slot.all = backend.createImageView(slot.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, layout_.levels);
            auto input = slot.source;
            for (unsigned level = 0; level < layout_.levels; ++level) {
                auto& mip = slot.mip[level];
                mip.view = backend.createImageView(slot.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1, level);
                mip.set = sets.at(i * layout_.levels + level);
                backend.writeDescriptorImage({mip.set, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, input, linear_,
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
                backend.writeDescriptorImage({mip.set, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, mip.view, VK_NULL_HANDLE,
                                              VK_IMAGE_LAYOUT_GENERAL});
                input = mip.view;
            }
        }
    } catch (...) {
        release();
        throw;
    }
}

BloomPyramid::~BloomPyramid() { release(); }

void BloomPyramid::release() noexcept {
    if (pool_) backend_.destroyDescriptorPool(pool_);
    for (auto& slot : slots_) {
        for (const auto& mip : slot.mip) if (mip.view) backend_.destroyImageView(mip.view);
        if (slot.all) backend_.destroyImageView(slot.all);
        if (slot.image.image) backend_.allocator().destroyImage(slot.image);
    }
    pipeline_.reset();
    if (layoutHandle_) backend_.destroyPipelineLayout(layoutHandle_);
    if (descriptors_) backend_.destroyDescriptorSetLayout(descriptors_);
    if (linear_) backend_.destroySampler(linear_);
}

BloomPyramid::Inputs BloomPyramid::schedule(RenderGraph& graph, unsigned index, RenderGraph::ResourceId source,
                                            float threshold, float softKnee, BloomExtraction signal,
                                            BloomReduction reduction) const {
    const auto& slot = slots_.at(index);
    if (!std::isfinite(softKnee) || softKnee < 0.F || softKnee > 1.F ||
        !std::isfinite(threshold) || threshold < 0.F || graph.imageView(source) != slot.source ||
        graph.image(source) == slot.image.image)
        throw std::invalid_argument("Invalid bloom extraction parameters or source image");
    const auto extraction = extractionFlags(signal, wide_, softKnee);
    const auto weighting = reductionFlags(reduction);
    Inputs inputs;
    auto previous = source;
    for (unsigned level = 0; level < layout_.levels; ++level) {
        rhi::ImageBarrierDesc image;
        image.image = slot.image.image;
        image.baseMipLevel = level;
        const auto& target = slot.mip[level];
        const auto name = "bloom-level-" + std::to_string(level);
        const auto output = graph.importImage(name, image, target.view);
        const auto size = layout_.extent(level);
        const Parameters values{threshold, weighting | (level == 0 ? extraction : (wide_ ? 2U : 0U))};
        const auto pass = graph.addCommandPass(name, [this, size, values, set = target.set](
            rhi::ICommandRecorder& commands) {
            commands.pushConstants(layoutHandle_, VK_SHADER_STAGE_COMPUTE_BIT, 0, &values, sizeof(values));
            ComputePass({size.width, size.height, 8, 8, 1, true}).record(commands, pipeline_->handle(), layoutHandle_, set);
        });
        graph.use(pass, previous, RenderGraphUsage::ComputeSampled, false);
        graph.use(pass, output, RenderGraphUsage::Storage, true);
        inputs.images[inputs.count++] = output;
        previous = output;
    }
    return inputs;
}

void BloomPyramid::Inputs::sample(RenderGraph& graph, RenderGraph::PassId pass) const {
    for (unsigned i = 0; i < count; ++i) graph.use(pass, images.at(i), RenderGraphUsage::Sampled, false);
}

} // namespace azurerender
