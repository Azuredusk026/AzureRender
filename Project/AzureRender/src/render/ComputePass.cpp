#include "ComputePass.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <cstring>
#include <stdexcept>
#include <utility>

namespace azurerender {

void requireComputeShaderHeader(const std::vector<char>& code, const char* diagnostic, std::size_t byteLimit) {
    constexpr std::size_t word = sizeof(std::uint32_t);
    if (code.size() < 5 * word || code.size() > byteLimit || code.size() % word != 0)
        throw std::invalid_argument(diagnostic);
    std::uint32_t magic;
    std::memcpy(&magic, code.data(), word);
    if (magic != 0x07230203U) throw std::invalid_argument(diagnostic);
}

VkPipeline createComputePipelineFromCode(rhi::IRhi& backend, VkPipelineLayout layout,
                                         const std::vector<char>& code, rhi::ShaderSpecialization specialization) {
    const rhi::ScopedShaderModule module(backend, code);
    return backend.createComputePipeline({module.get(), layout, std::move(specialization)});
}

ComputePass::ComputePass(ComputePassDesc desc) : desc_(desc) {
    if (desc_.localSizeX == 0 || desc_.localSizeY == 0 || desc_.localSizeZ == 0) {
        throw std::invalid_argument("Compute pass local size must be nonzero");
    }
}

ComputeDispatchSize ComputePass::dispatchSize() const noexcept {
    if (!desc_.enabled || desc_.width == 0 || desc_.height == 0) {
        return {};
    }
    return {1 + (desc_.width - 1) / desc_.localSizeX, 1 + (desc_.height - 1) / desc_.localSizeY, 1};
}

void ComputePass::record(rhi::ICommandRecorder& recorder, const VkPipeline pipeline, const VkPipelineLayout layout,
                         const VkDescriptorSet descriptorSet) const {
    const ComputeDispatchSize groups = dispatchSize();
    if (groups.x == 0 || groups.y == 0 || groups.z == 0) {
        return;
    }
    recorder.bindComputePipeline(pipeline);
    recorder.bindComputeDescriptorSet(layout, descriptorSet);
    recorder.dispatch(groups.x, groups.y, groups.z);
}

} // namespace azurerender
