#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace azurerender::rhi {

namespace {

bool earlyFragmentMain(const std::vector<char>& code) noexcept {
    if(code.size()<20||code.size()%4)return false;
    const auto word=[&](std::size_t index){std::uint32_t value;std::memcpy(&value,code.data()+index*4,4);return value;};
    if(word(0)!=0x07230203U)return false;
    std::uint32_t main=0;
    for(std::size_t index=5;index<code.size()/4;){
        const auto instruction=word(index),size=instruction>>16,opcode=instruction&65535U;
        if(!size||size>code.size()/4-index)return false;
        if(opcode==15&&size>=5&&word(index+1)==4
            &&std::memcmp(code.data()+(index+3)*4,"main",5)==0)main=word(index+2);
        if(opcode==16&&size>=3&&main&&word(index+1)==main&&word(index+2)==9)return true;
        index+=size;
    }
    return false;
}

template <typename Handle>
Handle fakeHandle(const std::uint64_t value) {
    if constexpr (std::is_pointer_v<Handle>) {
        return reinterpret_cast<Handle>(static_cast<std::uintptr_t>(value));
    } else {
        return static_cast<Handle>(value);
    }
}

template <typename Handle>
std::string hexHandle(const Handle handle) {
    char buffer[24];
    if constexpr (std::is_pointer_v<Handle>) {
        std::snprintf(buffer, sizeof(buffer), "%p", static_cast<const void*>(handle));
    } else {
        std::snprintf(
            buffer,
            sizeof(buffer),
            "0x%llx",
            static_cast<unsigned long long>(handle));
    }
    return buffer;
}

}  // namespace

// ---------------------------------------------------------------------------
// NullGpuAllocator
// ---------------------------------------------------------------------------

GpuBuffer NullGpuAllocator::createBuffer(
    const VkDeviceSize size,
    const VkBufferUsageFlags usage,
    const bool hostVisible) {
    if(allocationFailureAfter==0)throw std::bad_alloc();
    if(allocationFailureAfter>0)--allocationFailureAfter;
    (void)hostVisible;
    GpuBuffer result;
    result.buffer = fakeHandle<VkBuffer>(nextHandle_++);
    result.size = size;
    result.usage=usage;
    hostBlocks_.emplace_back(static_cast<std::size_t>(size));
    result.mapped = hostBlocks_.back().data();
    ++statistics_.bufferAllocations;
    ++statistics_.liveBuffers;
    statistics_.bufferBytes += size;
    statistics_.liveBufferBytes+=size;
    return result;
}

void NullGpuAllocator::destroyBuffer(GpuBuffer& buffer) noexcept {
    if (buffer.buffer != VK_NULL_HANDLE && statistics_.liveBuffers > 0) {
        --statistics_.liveBuffers;
        statistics_.liveBufferBytes-=buffer.size;
    }
    buffer = GpuBuffer{};
}

GpuImage NullGpuAllocator::createImage(
    const VkImageCreateInfo& createInfo,
    const bool hostVisible) {
    if(allocationFailureAfter==0)throw std::bad_alloc();
    if(allocationFailureAfter>0)--allocationFailureAfter;
    (void)hostVisible;
    GpuImage result;
    result.image = fakeHandle<VkImage>(nextHandle_++);
    result.width = createInfo.extent.width;
    result.height = createInfo.extent.height;
    result.mipLevels = createInfo.mipLevels;
    result.arrayLayers = createInfo.arrayLayers;
    result.depth = createInfo.extent.depth;
    ++statistics_.imageAllocations;
    ++statistics_.liveImages;
    const auto bytes=static_cast<VkDeviceSize>(result.width)*result.height*result.depth*4*result.arrayLayers
        *std::max(1U,static_cast<unsigned>(createInfo.samples));
    imageBytes_[result.image]=bytes;
    statistics_.imageBytes+=bytes;statistics_.liveImageBytes+=bytes;
    return result;
}

void NullGpuAllocator::destroyImage(GpuImage& image) noexcept {
    const auto found=imageBytes_.find(image.image);
    if (found!=imageBytes_.end()) {
        --statistics_.liveImages;
        statistics_.liveImageBytes-=found->second;imageBytes_.erase(found);
    }
    image = GpuImage{};
}

GpuImage NullGpuAllocator::createImage2D(
    const std::uint32_t width,
    const std::uint32_t height,
    const VkFormat format,
    const VkImageUsageFlags usage,
    const std::uint32_t mipLevels,
    const bool hostVisible) {
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = std::max(mipLevels, 1U);
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    return createImage(imageInfo, hostVisible);
}

void NullGpuAllocator::flush(
    const GpuBuffer& buffer,
    const VkDeviceSize offset,
    const VkDeviceSize size) {
    if (onFlush) onFlush(buffer, offset, size);
}

// ---------------------------------------------------------------------------
// NullRhi
// ---------------------------------------------------------------------------

template <typename Handle>
Handle NullRhi::mint(const char* name) {
    const Handle handle = fakeHandle<Handle>(nextHandle_++);
    calls.push_back({name, hexHandle(handle)});
    return handle;
}

void NullRhi::copyBuffer(
    const GpuBuffer& source,
    const GpuBuffer& destination,
    const VkDeviceSize size) {
    calls.push_back(
        {"copyBuffer",
         hexHandle(source.buffer) + " -> " + hexHandle(destination.buffer)
             + " (" + std::to_string(size) + " B)"});
}

void NullRhi::transitionImageLayout(
    const GpuImage& image,
    const VkImageLayout oldLayout,
    const VkImageLayout newLayout,
    const std::uint32_t mipLevels) {
    (void)mipLevels;
    calls.push_back(
        {"transitionImageLayout",
         hexHandle(image.image) + " " + std::to_string(oldLayout) + " -> "
             + std::to_string(newLayout)});
}

void NullRhi::copyBufferToImage(
    const GpuBuffer& source,
    const GpuImage& destination,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t mipLevels, const std::uint32_t bytesPerTexel) {
    if(collectImageUploads){ImageUpload upload{width,height,mipLevels,{},destination.depth};const auto* begin=static_cast<const std::uint8_t*>(source.mapped);if(begin)upload.pixels.assign(begin,begin+source.size);imageUploads.push_back(std::move(upload));}
    calls.push_back(
        {"copyBufferToImage",
         hexHandle(destination.image) + " " + std::to_string(width) + "x"
             + std::to_string(height) + " texelBytes=" + std::to_string(bytesPerTexel)});
}

void NullRhi::clearImage(const GpuImage& image) {
    calls.push_back({"clearImage", hexHandle(image.image)});
}

void NullRhi::generateMipmaps(
    const GpuImage& image,
    const VkFormat format,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t mipLevels) {
    (void)format;
    calls.push_back(
        {"generateMipmaps",
         hexHandle(image.image) + " " + std::to_string(width) + "x"
             + std::to_string(height) + " mips "
             + std::to_string(mipLevels)});
}

VkImageView NullRhi::createImageView(
    const VkImage image,
    const VkFormat format,
    const VkImageAspectFlags aspect,
    const std::uint32_t mipLevels,
    const std::uint32_t baseMipLevel,
    const VkImageViewType viewType,
    const std::uint32_t arrayLayers) {
    (void)image;
    (void)format;
    (void)aspect;
    (void)mipLevels;
    (void)baseMipLevel;
    const auto view=mint<VkImageView>("createImageView");
    calls.back().detail+=" type="+std::to_string(viewType)+" layers="+std::to_string(arrayLayers);
    return view;
}

void NullRhi::destroyImageView(const VkImageView view) {
    calls.push_back({"destroyImageView", hexHandle(view)});
}

VkSampler NullRhi::createSampler(const SamplerDesc& desc) {
    if (!desc.validBorderColor()) throw std::invalid_argument("Unsupported sampler border colour");
    if((desc.filter!=VK_FILTER_LINEAR&&desc.filter!=VK_FILTER_NEAREST)
        ||(desc.effectiveMagFilter()!=VK_FILTER_LINEAR&&desc.effectiveMagFilter()!=VK_FILTER_NEAREST))
        throw std::invalid_argument("Unsupported sampler filter");
    return mint<VkSampler>("createSampler");
}

void NullRhi::destroySampler(const VkSampler sampler) {
    calls.push_back({"destroySampler", hexHandle(sampler)});
}

void NullRhi::executeOneShot(
    const std::function<void(ICommandRecorder&)>& record) {
    NullCommandRecorder recorder;
    record(recorder);
    calls.push_back({"executeOneShot", std::to_string(recorder.calls.size())});
    calls.insert(calls.end(), recorder.calls.begin(), recorder.calls.end());
}

VkShaderModule NullRhi::createShaderModule(const std::vector<char>& code) {
    if (shaderModuleFailureAfter >= 0 && shaderModuleFailureAfter-- == 0)
        throw std::runtime_error("Injected shader module creation failure");
    const auto module=mint<VkShaderModule>("createShaderModule");
    if(earlyFragmentMain(code))calls.back().detail+=" earlyFragmentTests=1";
    return module;
}

void NullRhi::destroyShaderModule(const VkShaderModule shader) {
    calls.push_back({"destroyShaderModule", hexHandle(shader)});
}

VkPipelineLayout NullRhi::createPipelineLayout(
    const VkDescriptorSetLayout setLayout,
    const PushConstantRangeDesc* pushConstants) {
    (void)setLayout;
    (void)pushConstants;
    return mint<VkPipelineLayout>("createPipelineLayout");
}

VkPipelineLayout NullRhi::createPipelineLayoutForSets(const VkDescriptorSetLayout* layouts, std::uint32_t count,
                                                      const PushConstantRangeDesc* push) {
    if (count && !layouts) throw std::invalid_argument("Missing descriptor layouts");
    for (std::uint32_t i = 0; i < count; ++i)
        if (!layouts[i]) throw std::invalid_argument("An active descriptor layout is missing");
    auto layout = createPipelineLayout(count ? layouts[0] : VK_NULL_HANDLE, push);
    calls.back().detail += " sets=" + std::to_string(count);
    return layout;
}

void NullRhi::destroyPipelineLayout(const VkPipelineLayout layout) {
    calls.push_back({"destroyPipelineLayout", hexHandle(layout)});
}

VkPipeline NullRhi::createComputePipeline(const ComputePipelineDesc& desc) {
    validateShaderSpecialization(desc.specialization);
    if (!desc.shader || !desc.layout) throw std::invalid_argument("Compute pipeline requires shader and layout");
    const auto pipeline=mint<VkPipeline>("createComputePipeline");
    if(!desc.specialization.empty()){
        calls.back().detail+=" spec=";
        for(const auto& v:desc.specialization)calls.back().detail+=std::to_string(v.id)+":"+std::to_string(v.value)+"/";
    }
    return pipeline;
}
void NullCommandRecorder::bindComputePipeline(VkPipeline pipeline) {
    calls.push_back({"bindComputePipeline", hexHandle(pipeline)});
}
void NullCommandRecorder::bindComputeDescriptorSet(VkPipelineLayout layout, VkDescriptorSet set) {
    (void)layout;
    calls.push_back({"bindComputeDescriptorSet", hexHandle(set)});
}

VkPipeline NullRhi::createGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    validateDynamicAttachments(desc, dynamicRenderingSupported);
    const auto vertexBindings=resolveGraphicsVertexBindings(desc);
    validateShaderSpecialization(desc.vertexSpecialization);
    validateShaderSpecialization(desc.fragmentSpecialization);
    validateGraphicsColorWriteMasks(desc);
    validateGraphicsMultisampling(desc);
    if(desc.depthBiasExact&&!desc.depthBias)throw std::invalid_argument("Exact depth bias requires enabled depth bias");
    if(desc.depthBiasExact&&!supportsExactDepthBias())throw std::runtime_error("Exact depth bias is unavailable on this backend");
    if((supportedSamples&desc.rasterizationSamples)==0||desc.minSampleShading>0&&!supportsSampleShading())
        throw std::runtime_error("Requested raster sampling or sample shading is unavailable");
    const auto pass=renderPassSamples_.find(desc.renderPass);
    if(pass!=renderPassSamples_.end()&&pass->second!=desc.rasterizationSamples)
        throw std::invalid_argument("Pipeline and render pass sample counts must match");
    const VkPipeline pipeline = mint<VkPipeline>("createGraphicsPipeline");
    calls.back().detail +=
        " cull=" + std::to_string(desc.cullMode)
        + " front=" + std::to_string(desc.frontFace)
        + " blend=" + std::to_string(desc.alphaBlend)
        + " depth=" + std::to_string(desc.depthTest)
        + "/" + std::to_string(desc.depthWrite)
        + " compare="+std::to_string(desc.depthCompare)
        + " samples="+std::to_string(desc.rasterizationSamples)
        + " sampleShading="+std::to_string(desc.minSampleShading);
    calls.back().detail+=" fragment="+std::to_string(desc.fragmentShader!=VK_NULL_HANDLE);
    calls.back().detail+=" fragmentModule="+hexHandle(desc.fragmentShader);
    if(desc.depthBias)calls.back().detail+=" depthBias="+std::to_string(desc.depthBiasConstant)+"/"+std::to_string(desc.depthBiasSlope);
    if(desc.depthBiasExact)calls.back().detail+=" exactDepthBias=1";
    const auto recordSpecialization=[&](const char* name,const ShaderSpecialization& values){
        if(values.empty())return;
        calls.back().detail+=std::string(" ")+name+"=";
        for(const auto& v:values)calls.back().detail+=std::to_string(v.id)+":"+std::to_string(v.value)+"/";
    };
    recordSpecialization("vertexSpec",desc.vertexSpecialization);
    recordSpecialization("fragmentSpec",desc.fragmentSpecialization);
    if(!vertexBindings.empty()) {
        calls.back().detail+=" vertexBindings=";
        for(const auto& binding:vertexBindings)calls.back().detail+=std::to_string(binding.binding)+":"
            +std::to_string(binding.stride)+":"+std::to_string(binding.inputRate)+"/";
    }
    if(!desc.colorWriteMasks.empty()) {
        calls.back().detail+=" masks=";
        for(const auto mask:desc.colorWriteMasks)calls.back().detail+=std::to_string(mask)+"/";
    }
    return pipeline;
}

void NullRhi::destroyPipeline(const VkPipeline pipeline) {
    calls.push_back({"destroyPipeline", hexHandle(pipeline)});
}

VkDescriptorSetLayout NullRhi::createDescriptorSetLayout(
    const std::vector<DescriptorBindingDesc>& bindings) {
    descriptorLayouts.push_back(bindings);
    return mint<VkDescriptorSetLayout>(
        "createDescriptorSetLayout");
}

void NullRhi::destroyDescriptorSetLayout(const VkDescriptorSetLayout layout) {
    calls.push_back({"destroyDescriptorSetLayout", hexHandle(layout)});
}

VkDescriptorPool NullRhi::createDescriptorPool(const DescriptorPoolDesc& desc) {
    descriptorPools.push_back(desc);
    return mint<VkDescriptorPool>("createDescriptorPool");
}

void NullRhi::destroyDescriptorPool(const VkDescriptorPool pool) {
    calls.push_back({"destroyDescriptorPool", hexHandle(pool)});
}

std::vector<VkDescriptorSet> NullRhi::allocateDescriptorSets(
    const VkDescriptorPool pool,
    const VkDescriptorSetLayout layout,
    const std::uint32_t count) {
    (void)pool;
    (void)layout;
    std::vector<VkDescriptorSet> sets(count);
    for (auto& set : sets) {
        set = mint<VkDescriptorSet>("allocateDescriptorSet");
    }
    return sets;
}

void NullRhi::writeDescriptorImage(const DescriptorImageWrite& write) {
    descriptorImageWrites.push_back(write);
    calls.push_back(
        {"writeDescriptorImage",
         "set=" + hexHandle(write.set) + " binding="
             + std::to_string(write.binding)});
}

void NullRhi::writeDescriptorImageArray(
    const DescriptorImageArrayWrite& write) {
    calls.push_back(
        {"writeDescriptorImageArray",
         "set=" + hexHandle(write.set) + " binding="
             + std::to_string(write.binding) + " count="
             + std::to_string(write.elements.size())});
}

void NullRhi::writeDescriptorBuffer(const DescriptorBufferWrite& write) {
    descriptorBufferWrites.push_back(write);
    calls.push_back(
        {"writeDescriptorBuffer",
         "set=" + hexHandle(write.set) + " binding="
             + std::to_string(write.binding)});
}

VkRenderPass NullRhi::createRenderPass(const RenderPassDesc& desc) {
    validateRenderPassDesc(desc);
    const auto samples=desc.attachments.empty()?VK_SAMPLE_COUNT_1_BIT:desc.attachments.front().samples;
    if(!desc.attachments.empty()&&(supportedSamples&samples)==0)throw std::runtime_error("Requested attachment sampling is unavailable");
    const auto pass=mint<VkRenderPass>("createRenderPass");
    if(!desc.attachments.empty()){renderPassSamples_[pass]=samples;calls.back().detail+=" samples="+std::to_string(samples);}
    return pass;
}

void NullRhi::destroyRenderPass(const VkRenderPass renderPass) {
    renderPassSamples_.erase(renderPass);
    calls.push_back({"destroyRenderPass", hexHandle(renderPass)});
}

VkFramebuffer NullRhi::createFramebuffer(const FramebufferDesc& desc) {
    (void)desc;
    if (framebufferFailureAfter >= 0 && framebufferFailureAfter-- == 0)
        throw std::runtime_error("Injected framebuffer creation failure");
    return mint<VkFramebuffer>("createFramebuffer");
}

void NullRhi::destroyFramebuffer(const VkFramebuffer framebuffer) {
    calls.push_back({"destroyFramebuffer", hexHandle(framebuffer)});
}

// ---------------------------------------------------------------------------
// NullCommandRecorder
// ---------------------------------------------------------------------------

void NullCommandRecorder::beginRenderPass(const RenderPassBeginDesc& desc) {
    calls.push_back(
        {"beginRenderPass",
         hexHandle(desc.renderPass) + " "
             + std::to_string(desc.extent.width) + "x"
             + std::to_string(desc.extent.height)});
}

void NullCommandRecorder::endRenderPass() {
    calls.push_back({"endRenderPass", ""});
}

void NullCommandRecorder::setViewport(
    const float width,
    const float height,
    const float x,
    const float y) {
    calls.push_back(
        {"setViewport",
         std::to_string(width) + "x" + std::to_string(height) + "@"
             + std::to_string(x) + "," + std::to_string(y)});
}

void NullCommandRecorder::setScissor(
    const VkExtent2D extent,
    const VkOffset2D offset) {
    calls.push_back(
        {"setScissor",
         std::to_string(extent.width) + "x" + std::to_string(extent.height)
             + "@" + std::to_string(offset.x) + ","
             + std::to_string(offset.y)});
}

void NullCommandRecorder::bindPipeline(const VkPipeline pipeline) {
    calls.push_back({"bindPipeline", hexHandle(pipeline)});
}

void NullCommandRecorder::bindDescriptorSet(
    const VkPipelineLayout layout,
    const VkDescriptorSet set) {
    (void)layout;
    calls.push_back({"bindDescriptorSet", hexHandle(set)});
}

namespace {
std::string descriptorTable(VkPipelineLayout layout, const VkDescriptorSet* sets, std::uint32_t count) {
    if (!layout || !count || !sets) throw std::invalid_argument("Missing descriptor table");
    std::string detail;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (!sets[i]) throw std::invalid_argument("Incomplete descriptor table");
        if (i) detail += ' ';
        detail += hexHandle(sets[i]);
    }
    return detail;
}
} // namespace

void NullCommandRecorder::bindComputeDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                                     std::uint32_t count) {
    calls.push_back({"bindComputeDescriptorSet", descriptorTable(layout, sets, count)});
}

void NullCommandRecorder::bindGraphicsDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                                      std::uint32_t count) {
    calls.push_back({"bindDescriptorSet", descriptorTable(layout, sets, count)});
}

void NullCommandRecorder::pushConstants(
    const VkPipelineLayout layout,
    const VkShaderStageFlags stages,
    const std::uint32_t offset,
    const void* data,
    const std::uint32_t size) {
    (void)layout;
    (void)data;
    calls.push_back(
        {"pushConstants",
         "offset=" + std::to_string(offset) + " size="
             + std::to_string(size) + " stages=" + std::to_string(stages)});
}

void NullCommandRecorder::bindVertexBuffer(
    const VkBuffer buffer,
    const VkDeviceSize offset) {
    calls.push_back(
        {"bindVertexBuffer",
         hexHandle(buffer) + " +" + std::to_string(offset)});
}

void NullCommandRecorder::bindIndexBuffer(
    const VkBuffer buffer,
    const VkDeviceSize offset) {
    calls.push_back(
        {"bindIndexBuffer",
         hexHandle(buffer) + " +" + std::to_string(offset)});
}

void NullCommandRecorder::bindVertexStream(std::uint32_t binding,VkBuffer buffer,VkDeviceSize offset) {
    if(binding>=kMaximumVertexBindings||!buffer)throw std::invalid_argument("Invalid vertex stream binding or buffer");
    calls.push_back({"bindVertexStream","binding="+std::to_string(binding)+" "+hexHandle(buffer)+" +"+std::to_string(offset)});
}

void NullCommandRecorder::draw(const std::uint32_t vertexCount) {
    calls.push_back({"draw", std::to_string(vertexCount)});
}

void NullCommandRecorder::drawIndexed(
    const std::uint32_t indexCount,
    const std::uint32_t firstIndex,
    const std::uint32_t instanceCount,
    const std::uint32_t firstInstance) {
    calls.push_back(
        {"drawIndexed",
         std::to_string(indexCount) + " from "
             + std::to_string(firstIndex) + " x"
             + std::to_string(instanceCount) + " @"
             + std::to_string(firstInstance)});
}

void NullCommandRecorder::imageBarrier(const ImageBarrierDesc& barrier) {
    validateImageBarrier(barrier);
    calls.push_back(
        {"imageBarrier",
         hexHandle(barrier.image) + " " + std::to_string(barrier.oldLayout)
             + " -> " + std::to_string(barrier.newLayout)
             + " srcStage=" + std::to_string(barrier.srcStageMask)
             + " dstStage=" + std::to_string(barrier.dstStageMask)
             + " srcAccess=" + std::to_string(barrier.srcAccessMask)
             + " dstAccess=" + std::to_string(barrier.dstAccessMask)
             + " aspect=" + std::to_string(barrier.aspectMask)
             + " baseMip=" + std::to_string(barrier.baseMipLevel)
             + " mipLevels=" + std::to_string(barrier.mipLevels)});
}

void NullCommandRecorder::drawIndexedIndirect(
    VkBuffer buffer, VkDeviceSize offset, std::uint32_t drawCount,
    std::uint32_t stride) {
    if (drawCount == 0) return;
    if (buffer == VK_NULL_HANDLE || offset % 4 != 0
        || stride < sizeof(VkDrawIndexedIndirectCommand) || stride % 4 != 0)
        throw std::invalid_argument("Invalid indexed indirect draw parameters");
    calls.push_back({"drawIndexedIndirect", std::to_string(drawCount)
        + " @" + std::to_string(offset) + " stride " + std::to_string(stride)});
}

void NullCommandRecorder::dispatch(
    const std::uint32_t groupCountX,
    const std::uint32_t groupCountY,
    const std::uint32_t groupCountZ) {
    if (!groupCountX || !groupCountY || !groupCountZ) throw std::invalid_argument("Empty compute dispatch");
    calls.push_back({"dispatch", std::to_string(groupCountX) + "x"
        + std::to_string(groupCountY) + "x" + std::to_string(groupCountZ)});
}

void NullCommandRecorder::bufferBarrier(const BufferBarrierDesc& barrier) {
    barrier.ownership.validate();
    calls.push_back(
        {"bufferBarrier",
         hexHandle(barrier.buffer) + " offset="
             + std::to_string(barrier.offset) + " size="
             + std::to_string(barrier.size) + " srcAccess="
             + std::to_string(barrier.srcAccessMask) + " dstAccess="
             + std::to_string(barrier.dstAccessMask)
             + " srcStage=" + std::to_string(barrier.srcStageMask)
             + " dstStage=" + std::to_string(barrier.dstStageMask)});
}

void NullCommandRecorder::clearColorImage(
    const VkImage image,
    const VkImageLayout layout,
    const VkClearColorValue& color) {
    (void)layout;
    (void)color;
    calls.push_back({"clearColorImage", hexHandle(image)});
}

void NullCommandRecorder::copyColorImage(VkImage source, VkImage destination, VkExtent2D extent) {
    calls.push_back({"copyColorImage", hexHandle(source) + " -> " + hexHandle(destination) + " " +
                     std::to_string(extent.width) + "x" + std::to_string(extent.height)});
}

void NullCommandRecorder::copyImageToBuffer(
    const VkImage image,
    const VkBuffer buffer,
    const VkExtent2D extent) {
    (void)extent;
    calls.push_back(
        {"copyImageToBuffer",
         hexHandle(image) + " -> " + hexHandle(buffer)});
}

void NullCommandRecorder::writeTimestamp(
    const VkQueryPool pool,
    const std::uint32_t query,
    const VkPipelineStageFlagBits stage) {
    (void)pool;
    calls.push_back(
        {"writeTimestamp",
         "query=" + std::to_string(query)
             + " stage=" + std::to_string(stage)});
}

}  // namespace azurerender::rhi
