#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/RenderMath.hpp"
#include "render/SkinnedVertex.hpp"
#include "render/ComputePass.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>

namespace azurerender {
void SkinningAndCullingFeature::resize(const RenderContext& context) {
    skin_.occlusion.reset();
    skin_.conservativeClipMatrices.clear();
    skin_.occlusion.configure(*device_.rhi, *device_.allocator,
                              {static_cast<unsigned>(mesh::kMaxFramesInFlight), context.renderExtent,
                               context.scenePassDescription, context.depthFormat, context.computeShaders,
                               skin_.gpuCullingEnabled, context.depthTestEnabled, context.rasterizationSamples});
}

void SkinningAndCullingFeature::createJointBuffers() {
    if (inventory_.meshes.front().jointMatrices.empty()) {
        throw std::runtime_error("Asset has no joint-matrix fallback");
    }
    skin_.jointCapacity = 0;
    skin_.vertexCapacity = 0;
    std::vector<std::uint32_t> instanceCounts(inventory_.meshes.size(),
                                              view_.scene.nodes.size() == 1 ? skin_.qaInstanceCount : 0U);
    if (view_.scene.nodes.size() != 1) {
        for (const auto& node : view_.scene.nodes) {
            const auto it = inventory_.loadedResourceMeshKeys.find(node.resourceId);
            if (it != inventory_.loadedResourceMeshKeys.end()) ++instanceCounts.at(it->second);
        }
    }
    for (std::size_t key = 0; key < inventory_.meshes.size(); ++key) {
        const auto& mesh = inventory_.meshes.at(key);
        const auto count = instanceCounts[key];
        skin_.jointCapacity += static_cast<std::uint32_t>(mesh.jointMatrices.size()) * std::max(count, 1U);
        skin_.vertexCapacity += static_cast<std::uint32_t>(mesh.vertices.size()) * std::max(count, 1U);
    }
    skin_.jointBuffers.resize(mesh::kMaxFramesInFlight);
    for (auto& buffer : skin_.jointBuffers)
        buffer = device_.allocator->createBuffer(sizeof(std::array<float, 16>) *
                                                     static_cast<VkDeviceSize>(skin_.jointCapacity),
                                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
}

void SkinningAndCullingFeature::detach(const RenderContext&) noexcept {
    skin_.occlusion.reset();
    skin_.conservativeClipMatrices.clear();
    for (auto& resources : skin_.gpuCullingFrames)
        resources.reset();
    skin_.gpuCullingCapacities.fill(0);
    if (skin_.pipeline != VK_NULL_HANDLE) {
        device_.rhi->destroyPipeline(skin_.pipeline);
        skin_.pipeline = VK_NULL_HANDLE;
    }
    if (skin_.pipelineLayout != VK_NULL_HANDLE) {
        device_.rhi->destroyPipelineLayout(skin_.pipelineLayout);
        skin_.pipelineLayout = VK_NULL_HANDLE;
    }
    if (skin_.descriptorPool != VK_NULL_HANDLE) {
        device_.rhi->destroyDescriptorPool(skin_.descriptorPool);
        skin_.descriptorPool = VK_NULL_HANDLE;
    }
    if (skin_.descriptorSetLayout != VK_NULL_HANDLE) {
        device_.rhi->destroyDescriptorSetLayout(skin_.descriptorSetLayout);
        skin_.descriptorSetLayout = VK_NULL_HANDLE;
    }
    skin_.descriptorSets.clear();
    for (auto& buffer : skin_.jointBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    skin_.jointBuffers.clear();
    device_.allocator->destroyBuffer(skin_.morphTargetBuffer);
    for (auto& buffer : skin_.morphWeightBuffers)
        device_.allocator->destroyBuffer(buffer);
    skin_.morphGpuMeshes.clear();
    for (auto& buffer : skin_.instanceBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    skin_.instanceBuffers.clear();
    for (auto& buffer : skin_.skinnedVertexBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    skin_.skinnedVertexBuffers.clear();
    onFrameAbandoned();
    for (auto& cache : skin_.staticSkinningOutputs)
        cache.reset();

    skin_.snapshot.reset();
    skin_.instancePoses.clear();
    skin_.visibleInstances.clear();
    skin_.sceneInstances.clear();
}

void SkinningAndCullingFeature::attach(const RenderContext& context) {
    resize(context);
    createJointBuffers();
}

void SkinningAndCullingFeature::buildDeformationResources() {
    std::vector<std::uint32_t> morphWords{0, 0, 0};
    skin_.morphGpuMeshes.clear();
    for (const auto& mesh : inventory_.meshes)
        skin_.morphGpuMeshes.push_back(appendMorphGpuMesh(morphWords, mesh));
    skin_.morphTargetBuffer = device_.allocator->createBuffer(morphWords.size() * sizeof(std::uint32_t),
                                                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    std::memcpy(skin_.morphTargetBuffer.mapped, morphWords.data(), morphWords.size() * sizeof(std::uint32_t));
    device_.allocator->flush(skin_.morphTargetBuffer, 0, skin_.morphTargetBuffer.size);
    for (auto& buffer : skin_.morphWeightBuffers) {
        buffer = device_.allocator->createBuffer(sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        std::memset(buffer.mapped, 0, sizeof(float));
        device_.allocator->flush(buffer, 0, buffer.size);
    }
    if (!bindings_.computeSkinningEnabled) {
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Character skinning and morph: vertex-shader fallback path");
        return;
    }
    const auto createOutputBuffers = [this](const VkDeviceSize byteSize, std::vector<rhi::GpuBuffer>& buffers) {
        buffers.resize(mesh::kMaxFramesInFlight);
        for (rhi::GpuBuffer& buffer : buffers) {
            buffer = device_.allocator->createBuffer(
                byteSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, false);
        }
    };
    for (auto& cache : skin_.staticSkinningOutputs)
        cache.reset();
    createOutputBuffers(static_cast<VkDeviceSize>(skin_.vertexCapacity) * sizeof(GpuSkinnedVertex),
                        skin_.skinnedVertexBuffers);

    skin_.descriptorSetLayout = device_.rhi->createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
    });
    const std::uint32_t descriptorSetCount =
        static_cast<std::uint32_t>(mesh::kMaxFramesInFlight) * inventory_.meshResourceCount();
    rhi::DescriptorPoolDesc descriptorPool{};
    descriptorPool.sizes = {{
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        descriptorSetCount * 5,
    }};
    descriptorPool.maxSets = descriptorSetCount;
    skin_.descriptorPool = device_.rhi->createDescriptorPool(descriptorPool);
    skin_.descriptorSets =
        device_.rhi->allocateDescriptorSets(skin_.descriptorPool, skin_.descriptorSetLayout, descriptorSetCount);

    const auto shaderCode = azurerender::readBinaryFile(bindings_.shaderDirectory + "/skin.comp.spv");
    const VkShaderModule shader = device_.rhi->createShaderModule(shaderCode);
    const rhi::PushConstantRangeDesc pushRange{
        VK_SHADER_STAGE_COMPUTE_BIT,
        sizeof(mesh::SkinningPushConstants),
    };
    skin_.pipelineLayout = device_.rhi->createPipelineLayout(skin_.descriptorSetLayout, &pushRange);
    skin_.pipeline = device_.rhi->createComputePipeline({shader, skin_.pipelineLayout});
    device_.rhi->destroyShaderModule(shader);

    const auto writeSet = [this](const std::size_t frame, const std::uint32_t meshKey, const rhi::GpuBuffer& source,
                                 const rhi::GpuBuffer& destination) {
        const std::size_t setIndex = frame * inventory_.meshResourceCount() + meshKey;
        const VkDescriptorSet set = skin_.descriptorSets[setIndex];
        const std::array<rhi::DescriptorBufferWrite, 5> writes = {{
            {set, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, source.buffer, source.size},
            {set, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, skin_.jointBuffers[frame].buffer,
             skin_.jointBuffers[frame].size},
            {set, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, destination.buffer, destination.size},
            {set, 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, skin_.morphTargetBuffer.buffer,
             skin_.morphTargetBuffer.size},
            {set, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, skin_.morphWeightBuffers[frame].buffer,
             skin_.morphWeightBuffers[frame].size},
        }};
        for (const rhi::DescriptorBufferWrite& write : writes) {
            device_.rhi->writeDescriptorBuffer(write);
        }
    };
    for (std::size_t frame = 0; frame < mesh::kMaxFramesInFlight; ++frame) {
        for (std::uint32_t key = 0; key < inventory_.meshResourceCount(); ++key) {
            writeSet(frame, key, inventory_.gpu->at(key).vertices, skin_.skinnedVertexBuffers[frame]);
        }
    }
    azurerender::RuntimeDiagnostics::instance().info("render", "Character skinning and morph: Vulkan compute path");
}

void SkinningAndCullingFeature::recordComputeSkinningMesh(const RenderContext& context, const std::uint32_t meshKey,
                                                          rhi::ICommandRecorder& commands,
                                                          const std::vector<mesh::SkinningDispatch>& dispatches) {
    const LoadedAsset& mesh = inventory_.meshes.at(meshKey);
    const std::size_t setIndex = context.currentFrame * inventory_.meshResourceCount() + meshKey;
    for (const auto& dispatchItem : dispatches) {
        if (dispatchItem.meshKey != meshKey) continue;
        const auto& parameters = dispatchItem.parameters;
        commands.pushConstants(skin_.pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, &parameters,
                               sizeof(parameters));
        ComputePass dispatch(
            {static_cast<std::uint32_t>(mesh.vertices.size()), parameters.instanceCount, 64, 1, 1, true});
        dispatch.record(commands, skin_.pipeline, skin_.pipelineLayout, skin_.descriptorSets[setIndex]);
    }
}

void SkinningAndCullingFeature::noteSkinningOutputRecorded(mesh::SkinningOutputTicket ticket) {
    std::lock_guard<std::mutex> lock(skin_.recordedMutex);
    skin_.recordedSkinningOutputs.push_back(ticket);
}
void SkinningAndCullingFeature::onFrameSubmitted(std::uint64_t submission) noexcept {
    std::array<bool, mesh::kMaxFramesInFlight> seen{}, conflict{};
    {
        std::lock_guard<std::mutex> lock(skin_.recordedMutex);
        for (const auto& ticket : skin_.recordedSkinningOutputs) {
            seen[ticket.slot] = true;
            if (ticket.generation != skin_.staticSkinningOutputs[ticket.slot].generation())
                conflict[ticket.slot] = true;
        }
        skin_.recordedSkinningOutputs.clear();
    }
    for (std::size_t slot = 0; slot < mesh::kMaxFramesInFlight; ++slot) {
        auto& cache = skin_.staticSkinningOutputs[slot];
        if (conflict[slot])
            cache.invalidate();
        else if (seen[slot])
            cache.commit(cache.generation(), submission);
    }
}
void SkinningAndCullingFeature::onFrameAbandoned() noexcept {
    {
        std::lock_guard<std::mutex> lock(skin_.recordedMutex);
        skin_.recordedSkinningOutputs.clear();
    }
    for (auto& cache : skin_.staticSkinningOutputs)
        cache.cancel();
}

} // namespace azurerender
