#include "render/features/bloom/ProgressiveBloom.hpp"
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
constexpr auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto stage = VK_SHADER_STAGE_COMPUTE_BIT;
struct Push {
    ProgressiveBloomPlan::Operation operation;
    float threshold, knee, spread;
    float inverseWidth, inverseHeight;
};
static_assert(sizeof(Push) == 24);
} // namespace

ProgressiveBloom::ProgressiveBloom(rhi::IRhi& backend, VkExtent2D extent, unsigned levels, VkDeviceSize budget,
                                   const std::vector<VkImageView>& sources, const std::vector<char>& code,
                                   BloomReconstruction mode, unsigned resolution)
    : rhi_(backend),
      plan_(ProgressiveBloomPlan::build(extent, levels, static_cast<unsigned>(sources.size()), mode, resolution)) {
    if (sources.size() > 8 || std::find(sources.begin(), sources.end(), VK_NULL_HANDLE) != sources.end())
        throw std::invalid_argument("Missing progressive bloom source");
    if (plan_.bytes > budget || budget > 512ULL * 1024 * 1024)
        throw std::runtime_error("Progressive bloom exceeds view budget");
    if (!rhi_.supportsStorageImage(format) || !rhi_.supportsSampledImage(format, true) ||
        !(rhi_.imageSampleCounts(format, usage) & VK_SAMPLE_COUNT_1_BIT))
        throw std::runtime_error("Filtered storage HDR bloom format unavailable");
    requireComputeShaderHeader(code, "Missing progressive bloom shader");

    try {
        rhi::SamplerDesc desc;
        desc.filter = VK_FILTER_LINEAR;
        desc.addressU = desc.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        linear_ = rhi_.createSampler(desc);
        setLayout_ = rhi_.createDescriptorSetLayout({{0, sampled, 1, stage}, {1, sampled, 1, stage},
                                                     {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, stage}});
        const unsigned count = static_cast<unsigned>(plan_.steps.size() * sources.size());
        rhi::DescriptorPoolDesc pool;
        pool.maxSets = count;
        pool.sizes = {{sampled, 2 * count}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, count}};
        pool_ = rhi_.createDescriptorPool(pool);
        const auto sets = rhi_.allocateDescriptorSets(pool_, setLayout_, count);
        const rhi::PushConstantRangeDesc range{stage, sizeof(Push)};
        layout_ = rhi_.createPipelineLayout(setLayout_, &range);
        pipeline_ = std::make_unique<ComputeProgram>(rhi_, layout_, code);

        auto& allocator = rhi_.allocator();
        const auto baseline = allocator.statistics().liveImageBytes;
        slots_.resize(sources.size());
        std::size_t descriptor = 0;
        for (unsigned i = 0; i < sources.size(); ++i) {
            auto& slot = slots_[i];
            slot.source = sources[i];
            slot.images.resize(plan_.steps.size());
            const auto input = [&](unsigned j) {
                return j == ProgressiveBloomPlan::scene ? slot.source : slot.images.at(j).view;
            };
            for (unsigned j = 0; j < plan_.steps.size(); ++j) {
                const auto& step = plan_.steps[j];
                auto& image = slot.images[j];
                image.storage = allocator.createImage2D(step.extent.width, step.extent.height, format, usage);
                allocated_ = allocator.statistics().liveImageBytes - baseline;
                if (allocated_ > budget) throw std::runtime_error("Progressive bloom allocation exceeds view budget");
                image.view = rhi_.createImageView(image.storage.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
                image.descriptor = sets.at(descriptor++);
                auto primary = input(step.source);
                auto detail = step.detail == ProgressiveBloomPlan::scene ? primary : input(step.detail);
                rhi_.writeDescriptorImage({image.descriptor, 0, sampled, primary, linear_});
                rhi_.writeDescriptorImage({image.descriptor, 1, sampled, detail, linear_});
                rhi_.writeDescriptorImage({image.descriptor, 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, image.view,
                                           VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL});
            }
        }
    } catch (...) {
        release();
        throw;
    }
}

ProgressiveBloom::~ProgressiveBloom() { release(); }

void ProgressiveBloom::release() noexcept {
    if (pool_) rhi_.destroyDescriptorPool(pool_);
    for (auto& slot : slots_) {
        for (auto& image : slot.images) {
            if (image.view) rhi_.destroyImageView(image.view);
            if (image.storage.image) rhi_.allocator().destroyImage(image.storage);
        }
    }
    pipeline_.reset();
    if (layout_) rhi_.destroyPipelineLayout(layout_);
    if (setLayout_) rhi_.destroyDescriptorSetLayout(setLayout_);
    if (linear_) rhi_.destroySampler(linear_);
}

BloomPyramid::Inputs ProgressiveBloom::schedule(RenderGraph& graph, unsigned index, RenderGraph::ResourceId source,
                                                float threshold, float softKnee, float spread) const {
    const auto& slot = slots_.at(index);
    if (graph.imageView(source) != slot.source || !std::isfinite(threshold) || threshold < 0 ||
        !(softKnee >= 0 && softKnee <= 1 && spread >= 0 && spread <= 1))
        throw std::invalid_argument("Invalid progressive bloom parameters or source");
    for (const auto& target : slot.images)
        if (target.storage.image == graph.image(source)) throw std::invalid_argument("Bloom feedback loop");

    std::vector<RenderGraph::ResourceId> outputs;
    outputs.reserve(plan_.steps.size());
    for (unsigned i = 0; i < plan_.steps.size(); ++i) {
        const auto& step = plan_.steps[i];
        const auto& image = slot.images[i];
        const auto name = "bloom-progressive-" + std::to_string(i);
        rhi::ImageBarrierDesc initial;
        initial.image = image.storage.image;
        const auto output = graph.importImage(name, initial, image.view);
        const auto size = step.extent;
        const bool final = i + 1 == plan_.steps.size();
        const Push push{step.operation, threshold, softKnee, spread,
                        final ? 2.F / plan_.source.width : 1.F / size.width,
                        final ? 2.F / plan_.source.height : 1.F / size.height};
        const auto pass = graph.addCommandPass(name, [this, size, push, set = image.descriptor](
            rhi::ICommandRecorder& commands) {
            commands.pushConstants(layout_, stage, 0, &push, sizeof(push));
            ComputePass({size.width, size.height, 8, 8, 1, true}).record(commands, pipeline_->handle(), layout_, set);
        });
        const auto input = step.source == ProgressiveBloomPlan::scene ? source : outputs.at(step.source);
        graph.use(pass, input, RenderGraphUsage::ComputeSampled, false);
        if (step.detail != ProgressiveBloomPlan::scene)
            graph.use(pass, outputs.at(step.detail), RenderGraphUsage::ComputeSampled, false);
        graph.use(pass, output, RenderGraphUsage::Storage, true);
        outputs.push_back(output);
    }
    return {1, {outputs.back()}};
}
} // namespace azurerender
