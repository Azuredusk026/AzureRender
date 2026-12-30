#include "scenes/mesh/MeshAssetLoader.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/ComputePass.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/ScopedShaderModule.hpp"
#include <algorithm>
#include <array>

namespace azurerender {
namespace {
// Mirrors the std430 block in ibl_prefilter.comp. Fits Vulkan's guaranteed
// 128-byte push-constant limit and requires no persistent scene buffer.
struct PrefilterParameters {
    float roughness;
    std::uint32_t samples;
    std::uint32_t mode; // 0 = legacy, 1 = filtered importance sampling, 2 = diffuse
    WorldDiffuse irradiance;
};
static_assert(sizeof(PrefilterParameters) == 120);

// GPU execution is synchronous here. Release the scratch pool, per-level
// views and prefilter program as soon as the image is ready for sampling.
struct PrefilterResources {
    explicit PrefilterResources(rhi::IRhi& device) : gpu(device) {}
    PrefilterResources(const PrefilterResources&) = delete;
    PrefilterResources& operator=(const PrefilterResources&) = delete;
    ~PrefilterResources() {
        if (pipeline) gpu.destroyPipeline(pipeline);
        if (pipelineLayout) gpu.destroyPipelineLayout(pipelineLayout);
        if (pool) gpu.destroyDescriptorPool(pool);
        if (setLayout) gpu.destroyDescriptorSetLayout(setLayout);
        for (auto view : levelViews) gpu.destroyImageView(view);
        if (baseView) gpu.destroyImageView(baseView);
    }
    rhi::IRhi& gpu;
    VkImageView baseView{};
    std::vector<VkImageView> levelViews;
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool pool{};
    std::vector<VkDescriptorSet> sets;
    VkPipelineLayout pipelineLayout{};
    VkPipeline pipeline{};
};
} // namespace

void mesh::MeshAssetLoader::createEnvironmentPrefilter(const GpuTexture& texture, const WorldRadiance* world) {
    if (texture.image.image == VK_NULL_HANDLE ||
        texture.view == VK_NULL_HANDLE || mesh::kEnvironmentMipLevels < 2) {
        return;
    }
    PrefilterResources scratch(*data_.device.rhi);
    constexpr VkShaderStageFlags kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    scratch.setLayout = data_.device.rhi->createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kCompute},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, kCompute},
    });
    const std::uint32_t prefilterCount = mesh::kEnvironmentMipLevels - 1;
    rhi::DescriptorPoolDesc pool{};
    pool.sizes = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, prefilterCount},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, prefilterCount},
    };
    pool.maxSets = prefilterCount;
    scratch.pool = data_.device.rhi->createDescriptorPool(pool);
    scratch.sets = data_.device.rhi->allocateDescriptorSets(
        scratch.pool, scratch.setLayout, prefilterCount);

    scratch.baseView =
        data_.device.rhi->createImageView(texture.image.image,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, 0);
    scratch.levelViews.reserve(2 * prefilterCount);
    for (std::uint32_t level = 1; level < mesh::kEnvironmentMipLevels; ++level) {
        const VkImageView destinationView =
            data_.device.rhi->createImageView(texture.image.image,
                                              VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, level);
        scratch.levelViews.push_back(destinationView);
        const std::size_t setIndex = level - 1;

        rhi::DescriptorImageWrite source{};
        source.set = scratch.sets[setIndex];
        source.binding = 0;
        source.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        source.view = scratch.baseView;
        // Coarser blit levels still contain the original radiance. Read a
        // disjoint subresource range, then overwrite those levels in order.
        if (world && level < prefilterCount) {
            source.view = data_.device.rhi->createImageView(texture.image.image,
                VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, prefilterCount - level, level + 1);
            scratch.levelViews.push_back(source.view);
        }
        source.sampler = texture.sampler;
        source.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        data_.device.rhi->writeDescriptorImage(source);

        rhi::DescriptorImageWrite destination{};
        destination.set = scratch.sets[setIndex];
        destination.binding = 1;
        destination.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        destination.view = destinationView;
        destination.layout = VK_IMAGE_LAYOUT_GENERAL;
        data_.device.rhi->writeDescriptorImage(destination);
    }

    {
        const auto code = readBinaryFile(data_.bindings.shaderDirectory + "/ibl_prefilter.comp.spv");
        const rhi::ScopedShaderModule shader(*data_.device.rhi, code);
        const rhi::PushConstantRangeDesc pushRange{VK_SHADER_STAGE_COMPUTE_BIT,
                                                   sizeof(PrefilterParameters)};
        scratch.pipelineLayout =
            data_.device.rhi->createPipelineLayout(scratch.setLayout, &pushRange);
        scratch.pipeline =
            data_.device.rhi->createComputePipeline({shader.get(), scratch.pipelineLayout});
    }

    data_.device.rhi->executeOneShot([&scratch, &texture, world](rhi::ICommandRecorder& commands) {
        // Transfer-produced levels will be sampled in compute before they are
        // filtered. Keep level 0 untouched and preserve the first sharp mip.
        rhi::ImageBarrierDesc ready{};
        ready.image = texture.image.image;
        ready.oldLayout = ready.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ready.mipLevels = mesh::kEnvironmentMipLevels;
        ready.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        ready.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        commands.imageBarrier(ready);
        for (std::uint32_t level = world ? 2U : 1U; level < mesh::kEnvironmentMipLevels; ++level) {
            rhi::ImageBarrierDesc toStorage{};
            toStorage.image = texture.image.image;
            toStorage.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toStorage.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toStorage.mipLevels = 1;
            toStorage.baseMipLevel = level;
            toStorage.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toStorage.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toStorage.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toStorage.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            commands.imageBarrier(toStorage);

            commands.bindComputePipeline(scratch.pipeline);
            commands.bindComputeDescriptorSet(scratch.pipelineLayout,
                                              scratch.sets[level - 1]);
            const PrefilterParameters parameters{
                static_cast<float>(level) / static_cast<float>(mesh::kEnvironmentMipLevels - 1),
                world && level > 3 ? 96U : mesh::kIblPrefilterSamples,
                world ? (level + 1 == mesh::kEnvironmentMipLevels ? 2U : 1U) : 0U,
                world ? world->diffuse : WorldDiffuse{},
            };
            commands.pushConstants(scratch.pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                   &parameters, sizeof(parameters));
            const VkExtent3D extent = {
                std::max(texture.image.width >> level, 1U),
                std::max(texture.image.height >> level, 1U),
                1,
            };
            commands.dispatch((extent.width + 7) / 8, (extent.height + 7) / 8, 1);

            rhi::ImageBarrierDesc toSampled{};
            toSampled.image = texture.image.image;
            toSampled.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toSampled.mipLevels = 1;
            toSampled.baseMipLevel = level;
            toSampled.srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toSampled.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toSampled.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            commands.imageBarrier(toSampled);
        }
    });
    azurerender::RuntimeDiagnostics::instance().info("render",
                                                     "Character IBL: GPU-prefiltered environment mip chain");
}

} // namespace azurerender
