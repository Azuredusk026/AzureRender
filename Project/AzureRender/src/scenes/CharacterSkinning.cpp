#include "scenes/CharacterSceneRenderer.hpp"
#include "render/SkinnedVertex.hpp"
#include "render/ComputePass.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>

namespace azurerender {
void CharacterSceneRenderer::createComputeSkinningResources() {
    meshResourceCount_ =
        static_cast<std::uint32_t>(additionalResources_.size() + 1);
    std::vector<std::uint32_t> morphWords{0,0,0};
    morphGpuMeshes_.clear();
    for(std::uint32_t key=0;key<meshResourceCount_;++key)
        morphGpuMeshes_.push_back(appendMorphGpuMesh(morphWords,key==0?asset_:additionalResources_[key-1]->asset));
    morphTargetBuffer_=allocator_->createBuffer(morphWords.size()*sizeof(std::uint32_t),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
    std::memcpy(morphTargetBuffer_.mapped,morphWords.data(),morphWords.size()*sizeof(std::uint32_t));
    allocator_->flush(morphTargetBuffer_,0,morphTargetBuffer_.size);
    for(auto& buffer:morphWeightBuffers_){buffer=allocator_->createBuffer(sizeof(float),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
        std::memset(buffer.mapped,0,sizeof(float));allocator_->flush(buffer,0,buffer.size);}
    if (!computeSkinningEnabled_) {
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Character skinning and morph: vertex-shader fallback path");
        return;
    }
    const auto createOutputBuffers = [this](
        const VkDeviceSize byteSize,
        std::vector<rhi::GpuBuffer>& buffers) {
        buffers.resize(kMaxFramesInFlight);
        for (rhi::GpuBuffer& buffer : buffers) {
            buffer = allocator_->createBuffer(
                byteSize,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                    | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                false);
        }
    };
    for(auto& cache:staticSkinningOutputs_)cache.reset();
    createOutputBuffers(static_cast<VkDeviceSize>(vertexCapacity_) * sizeof(GpuSkinnedVertex), skinnedVertexBuffers_);

    skinningDescriptorSetLayout_ = rhi_->createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
    });
    const std::uint32_t descriptorSetCount =
        static_cast<std::uint32_t>(kMaxFramesInFlight) * meshResourceCount_;
    rhi::DescriptorPoolDesc descriptorPool{};
    descriptorPool.sizes = {{
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        descriptorSetCount * 5,
    }};
    descriptorPool.maxSets = descriptorSetCount;
    skinningDescriptorPool_ = rhi_->createDescriptorPool(descriptorPool);
    skinningDescriptorSets_ = rhi_->allocateDescriptorSets(
        skinningDescriptorPool_, skinningDescriptorSetLayout_, descriptorSetCount);

    const auto shaderCode = azurerender::readBinaryFile(
        shaderDirectory_ + "/skin.comp.spv");
    const VkShaderModule shader = rhi_->createShaderModule(shaderCode);
    const rhi::PushConstantRangeDesc pushRange{
        VK_SHADER_STAGE_COMPUTE_BIT,
        sizeof(SkinningPushConstants),
    };
    skinningPipelineLayout_ =
        rhi_->createPipelineLayout(skinningDescriptorSetLayout_, &pushRange);
    skinningPipeline_ = rhi_->createComputePipeline(
        {shader, skinningPipelineLayout_});
    destroyUvShaderModule(shader);

    const auto writeSet = [this](const std::size_t frame,
        const std::uint32_t meshKey,
        const rhi::GpuBuffer& source,
        const rhi::GpuBuffer& destination) {
        const std::size_t setIndex =
            frame * meshResourceCount_ + meshKey;
        const VkDescriptorSet set = skinningDescriptorSets_[setIndex];
        const std::array<rhi::DescriptorBufferWrite, 5> writes = {{
            {set, 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             source.buffer, source.size},
            {set, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             jointBuffers_[frame].buffer, jointBuffers_[frame].size},
            {set, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             destination.buffer, destination.size},
            {set,3,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphTargetBuffer_.buffer,morphTargetBuffer_.size},
            {set,4,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphWeightBuffers_[frame].buffer,morphWeightBuffers_[frame].size},
        }};
        for (const rhi::DescriptorBufferWrite& write : writes) {
            rhi_->writeDescriptorBuffer(write);
        }
    };
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
        writeSet(frame, 0, vertexBuffer_, skinnedVertexBuffers_[frame]);
        for (std::size_t index = 0; index < additionalResources_.size(); ++index) {
            AdditionalResource& resource = *additionalResources_[index];
            writeSet(
                frame,
                static_cast<std::uint32_t>(index + 1),
                resource.vertexBuffer,
                skinnedVertexBuffers_[frame]);
        }
    }
    azurerender::RuntimeDiagnostics::instance().info(
        "render", "Character skinning and morph: Vulkan compute path");
}

void CharacterSceneRenderer::recordComputeSkinningMesh(
    const RenderContext& context,
    const std::uint32_t meshKey, rhi::ICommandRecorder* recorder,
    const std::vector<SkinningDispatch>* dispatches) {
    auto& commands = recorder != nullptr ? *recorder : *context.commands;
    const LoadedAsset& mesh = meshKey == 0
        ? asset_
        : additionalResources_[meshKey - 1]->asset;
    const std::size_t setIndex = context.currentFrame * meshResourceCount_ + meshKey;
    for (const auto& dispatchItem : dispatches ? *dispatches : skinningDispatches_) {
        if (dispatchItem.meshKey != meshKey) continue;
        const auto& parameters=dispatchItem.parameters;
        commands.pushConstants(skinningPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, &parameters, sizeof(parameters));
        ComputePass dispatch({static_cast<std::uint32_t>(mesh.vertices.size()), parameters.instanceCount, 64, 1, 1, true});
        dispatch.record(commands, skinningPipeline_, skinningPipelineLayout_, skinningDescriptorSets_[setIndex]);
    }

}

void CharacterSceneRenderer::recordComputeSkinning(
    const RenderContext& context) {
    if (!computeSkinningEnabled_) {
        return;
    }
    for (std::uint32_t meshKey = 0; meshKey < meshResourceCount_; ++meshKey) {
        recordComputeSkinningMesh(context, meshKey);
    }
    const auto& output=skinnedVertexBuffers_[context.currentFrame];
    context.commands->bufferBarrier({output.buffer,0,output.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
    noteSkinningOutputRecorded(skinningOutputTicket_);
}

void CharacterSceneRenderer::noteSkinningOutputRecorded(SkinningOutputTicket ticket){
    std::lock_guard<std::mutex> lock(skinningRecordedMutex_);
    recordedSkinningOutputs_.push_back(ticket);
}
void CharacterSceneRenderer::commitSkinningOutputs(std::uint64_t submission)noexcept{
    std::array<bool,kMaxFramesInFlight> seen{},conflict{};
    {
        std::lock_guard<std::mutex> lock(skinningRecordedMutex_);
        for(const auto& ticket:recordedSkinningOutputs_){
            seen[ticket.slot]=true;
            if(ticket.generation!=staticSkinningOutputs_[ticket.slot].generation())conflict[ticket.slot]=true;
        }
        recordedSkinningOutputs_.clear();
    }
    for(std::size_t slot=0;slot<kMaxFramesInFlight;++slot){
        auto& cache=staticSkinningOutputs_[slot];
        if(conflict[slot])cache.invalidate();
        else if(seen[slot])cache.commit(cache.generation(),submission);
    }
}
void CharacterSceneRenderer::abandonSkinningOutputs()noexcept{
    {std::lock_guard<std::mutex> lock(skinningRecordedMutex_);recordedSkinningOutputs_.clear();}
    for(auto& cache:staticSkinningOutputs_)cache.cancel();
}

} // namespace azurerender
