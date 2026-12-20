#include "support/VulkanComputeFixture.hpp"
#include "resources/BinaryFile.hpp"
#include "render/SurfaceRadianceCache.hpp"

using namespace azurerender;
int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("Expected shader directory");
    const std::string directory = argv[1];
    test::VulkanComputeFixture host(true);
    auto& backend = *host.backend;
    constexpr unsigned pixels = 17 * 9;
    {
        OpaqueRadianceCache cache(backend, {17,9}, 2, host.properties.limits.maxStorageBufferRange,
                                  readBinaryFile(directory + "/shadow_history_clear.comp.spv"));
        VkDescriptorSetLayout descriptors{};
        VkDescriptorPool pool{};
        VkPipelineLayout layout{};
        VkShaderModule shader{};
        VkPipeline pipeline{};
        rhi::GpuBuffer readback{};
        auto cleanup = std::unique_ptr<void, std::function<void(void*)>>(&host, [&](void*) {
            if (pipeline) backend.destroyPipeline(pipeline);
            if (shader) backend.destroyShaderModule(shader);
            if (layout) backend.destroyPipelineLayout(layout);
            if (pool) backend.destroyDescriptorPool(pool);
            if (descriptors) backend.destroyDescriptorSetLayout(descriptors);
            host.allocator.destroyBuffer(readback);
        });
        readback = host.allocator.createBuffer(cache.buffer(0).size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
        descriptors = backend.createDescriptorSetLayout({
            {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}});
        layout = backend.createPipelineLayout(descriptors, nullptr);
        shader = backend.createShaderModule(readBinaryFile(directory + "/probes/opaque_radiance_test.comp.spv"));
        pipeline = backend.createComputePipeline({shader, layout});
        rhi::DescriptorPoolDesc desc;
        desc.maxSets = 2;
        desc.sizes = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
        pool = backend.createDescriptorPool(desc);
        const auto sets = backend.allocateDescriptorSets(pool, descriptors, 2);
        for (unsigned slot : {0U,1U,0U,1U}) {
            const auto& buffer = cache.buffer(slot);
            backend.writeDescriptorBuffer({sets.at(slot),0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer.buffer,buffer.size});
            host.submit([&](rhi::ICommandRecorder& commands, VkCommandBuffer raw) {
                cache.recordClear(commands,slot);
                commands.bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT});
                commands.bindComputePipeline(pipeline);
                commands.bindComputeDescriptorSet(layout,sets.at(slot));
                commands.dispatch((2*pixels+63)/64,1,1);
                commands.bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT});
                commands.dispatch(1,1,1);
                commands.bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT});
                VkBufferCopy copy{0,0,buffer.size};
                vkCmdCopyBuffer(raw,buffer.buffer,readback.buffer,1,&copy);
                commands.bufferBarrier({readback.buffer,0,readback.size,VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
            });
            host.allocator.invalidate(readback,0,buffer.size);
            const auto* words = static_cast<const std::uint32_t*>(readback.mapped);
            for (unsigned i=0;i<pixels;++i) {
                if (i%3==0) {
                    if (words[i]!=UINT32_MAX) throw std::runtime_error("Unclaimed pixel accepted");
                } else if (i%3==1) {
                    if (words[i]!=1 || words[pixels+4*i+2]!=i || words[5*pixels+6*i+5]!=0x40400000U)
                        throw std::runtime_error("Unique surface payload mismatch");
                } else if (words[i]!=0) throw std::runtime_error("Overlapping owners accepted");
            }
        }
    }
    if (host.errors.load() || host.allocator.statistics().liveBuffers)
        throw std::runtime_error("Opaque cache validation or lifetime failure");
    std::cout << "Opaque radiance ownership, tail clear and slot reuse passed\n";
    return 0;
} catch (const test::VulkanFeatureUnavailable& e) {
    std::cerr << e.what() << '\n';
    return 77;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
