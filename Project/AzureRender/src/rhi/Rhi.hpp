#pragma once

#include "rhi/IGpuAllocator.hpp"
#include "rhi/SamplerDesc.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <cmath>
#include <stdexcept>
#include <vector>

// Narrow RHI boundary for the renderer. The interface deliberately mirrors
// Vulkan types (formats, layouts, compare ops) instead of inventing a
// parallel enum universe: the goals are a single call funnel, explicit
// ownership, and a recording mock for pass tests — not API neutrality.
//
// Two implementations exist: VulkanRhi forwards to the device, NullRhi
// records the call sequence for unit tests without a GPU.

namespace azurerender::rhi {

// Raw 32-bit SPIR-V values; booleans use VkBool32, floats use their bit pattern.
struct ShaderSpecializationConstant { std::uint32_t id=0,value=0; };
using ShaderSpecialization = std::vector<ShaderSpecializationConstant>;
inline constexpr std::size_t kMaxShaderSpecializationConstants=16;
inline void validateShaderSpecialization(const ShaderSpecialization& values) {
    if(values.size()>kMaxShaderSpecializationConstants)
        throw std::invalid_argument("Shader specialization exceeds sixteen constants per stage");
    for(std::size_t i=0;i<values.size();++i)for(std::size_t j=0;j<i;++j)
        if(values[i].id==values[j].id)
            throw std::invalid_argument("Shader specialization IDs must be unique within a stage");
}

struct ComputePipelineDesc {
    VkShaderModule shader = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    ShaderSpecialization specialization;
};

struct DescriptorBindingDesc {
    std::uint32_t binding = 0;
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    std::uint32_t count = 1;
    VkShaderStageFlags stages = 0;
};

struct DescriptorPoolSizeDesc {
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    std::uint32_t count = 1;
};

struct DescriptorPoolDesc {
    std::vector<DescriptorPoolSizeDesc> sizes;
    std::uint32_t maxSets = 1;
};

struct DescriptorImageWrite {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t binding = 0;
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
};

struct DescriptorImageArrayWrite {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t binding = 0;
    std::vector<VkDescriptorImageInfo> elements;
};

struct DescriptorBufferWrite {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t binding = 0;
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize range = 0;
};

struct PushConstantRangeDesc {
    VkShaderStageFlags stages = 0;
    std::uint32_t size = 0;
};

struct VertexAttributeDesc {
    std::uint32_t location = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::uint32_t offset = 0;
    std::uint32_t binding = 0;
};

struct VertexBindingDesc {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    VkVertexInputRate inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
};

enum class PrimaryColorBlend { Alpha, Multiply, Additive };

struct DynamicPipelineAttachments {
    std::vector<VkFormat> colorFormats;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat stencilFormat = VK_FORMAT_UNDEFINED;
};

struct GraphicsPipelineDesc {
    VkShaderModule vertexShader = VK_NULL_HANDLE;
    VkShaderModule fragmentShader = VK_NULL_HANDLE;

    // Empty vertexStride means a fullscreen pipeline with no vertex input.
    std::uint32_t vertexStride = 0;
    std::vector<VertexAttributeDesc> vertexAttributes;
    // Explicit streams use vertexStride=0; an empty list uses the single-stream shorthand.
    std::vector<VertexBindingDesc> vertexBindings;

    VkCullModeFlags cullMode = VK_CULL_MODE_BACK_BIT;
    VkFrontFace frontFace = VK_FRONT_FACE_CLOCKWISE;
    bool depthBias = false;
    float depthBiasConstant = 0.0F;
    float depthBiasSlope = 0.0F;

    bool depthTest = true;
    bool depthWrite = true;

    bool alphaBlend = false;
    bool premultipliedAlpha = false;
    // Multiply consumes a precomputed RGB factor, preserves destination alpha
    // and leaves every secondary attachment intact. Enabled by alphaBlend.
    PrimaryColorBlend primaryColorBlend = PrimaryColorBlend::Alpha;
    // 0 for depth-only passes.
    std::uint32_t colorAttachmentCount = 0;

    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkCompareOp depthCompare = VK_COMPARE_OP_LESS;
    // Empty uses RGBA on every color attachment. Otherwise one mask per
    // attachment, including zero for read-preserved scene color.
    std::vector<VkColorComponentFlags> colorWriteMasks;
    VkSampleCountFlagBits rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    float minSampleShading = 0;
    // Use one depth-format unit without implementation-dependent scaling.
    // Requires enabled depth bias and supportsExactDepthBias().
    bool depthBiasExact = false;
    ShaderSpecialization vertexSpecialization;
    ShaderSpecialization fragmentSpecialization;
    // A fixed state shared by front and back faces.
    std::optional<VkStencilOpState> stencil;
    std::optional<DynamicPipelineAttachments> dynamicAttachments;
};

inline void validateDynamicAttachments(const GraphicsPipelineDesc& desc, bool supported) {
    if (!desc.dynamicAttachments) return;
    if (!supported) throw std::runtime_error("Dynamic rendering is unavailable");
    const auto& attachments = *desc.dynamicAttachments;
    if (desc.renderPass || attachments.colorFormats.size() != desc.colorAttachmentCount)
        throw std::invalid_argument("Dynamic attachment layout conflicts with the pipeline render target");
    const auto depth = attachments.depthFormat;
    const auto stencil = attachments.stencilFormat;
    const auto combined = [](VkFormat format) {
        return format == VK_FORMAT_D16_UNORM_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT
            || format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    };
    const auto depthOnly = [](VkFormat format) {
        return format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_X8_D24_UNORM_PACK32 || format == VK_FORMAT_D32_SFLOAT;
    };
    if ((depth != VK_FORMAT_UNDEFINED && !depthOnly(depth) && !combined(depth))
        || (stencil != VK_FORMAT_UNDEFINED && stencil != VK_FORMAT_S8_UINT && !combined(stencil))
        || (depth != VK_FORMAT_UNDEFINED && stencil != VK_FORMAT_UNDEFINED && depth != stencil))
        throw std::invalid_argument("Invalid dynamic depth/stencil attachment formats");
    for (const auto format : attachments.colorFormats)
        if (depthOnly(format) || combined(format) || format == VK_FORMAT_S8_UINT)
            throw std::invalid_argument("Depth/stencil format used as a dynamic color attachment");
}

inline constexpr std::uint32_t kMaximumVertexBindings=16;
inline std::vector<VertexBindingDesc> resolveGraphicsVertexBindings(const GraphicsPipelineDesc& desc) {
    auto bindings=desc.vertexBindings;
    if(!bindings.empty()&&desc.vertexStride)throw std::invalid_argument("Explicit vertex bindings require zero shorthand stride");
    if(bindings.empty()&&desc.vertexStride)bindings.push_back({0,desc.vertexStride,VK_VERTEX_INPUT_RATE_VERTEX});
    if(bindings.size()>kMaximumVertexBindings||desc.vertexAttributes.size()>16)
        throw std::invalid_argument("Vertex input exceeds the portable binding or attribute budget");
    for(std::size_t i=0;i<bindings.size();++i) {
        const auto& binding=bindings[i];
        if(binding.binding>=kMaximumVertexBindings||binding.stride>2048
            ||(binding.inputRate!=VK_VERTEX_INPUT_RATE_VERTEX&&binding.inputRate!=VK_VERTEX_INPUT_RATE_INSTANCE))
            throw std::invalid_argument("Invalid vertex binding or stride");
        for(std::size_t j=0;j<i;++j)if(bindings[j].binding==binding.binding)
            throw std::invalid_argument("Duplicate vertex binding");
    }
    for(std::size_t i=0;i<desc.vertexAttributes.size();++i) {
        const auto& attribute=desc.vertexAttributes[i];bool found=false;
        for(const auto& binding:bindings)found|=binding.binding==attribute.binding;
        if(!found||attribute.location>=16||attribute.offset>2047||attribute.format==VK_FORMAT_UNDEFINED)
            throw std::invalid_argument("Invalid vertex attribute binding, location, offset or format");
        for(std::size_t j=0;j<i;++j)if(desc.vertexAttributes[j].location==attribute.location)
            throw std::invalid_argument("Duplicate vertex attribute location");
    }
    return bindings;
}

inline bool validSampleCount(VkSampleCountFlagBits samples) {
    const auto value=static_cast<std::uint32_t>(samples);
    return value>0&&value<=64&&(value&(value-1))==0;
}
inline void validateGraphicsMultisampling(const GraphicsPipelineDesc& desc) {
    if(!validSampleCount(desc.rasterizationSamples)||!std::isfinite(desc.minSampleShading)
        ||desc.minSampleShading<0||desc.minSampleShading>1)
        throw std::invalid_argument("Multisampling requires a valid sample count and a finite shading fraction within 0..1");
}

inline void validateGraphicsColorWriteMasks(const GraphicsPipelineDesc& desc) {
    if(!desc.colorWriteMasks.empty()&&desc.colorWriteMasks.size()!=desc.colorAttachmentCount)
        throw std::invalid_argument("Color write masks must match the color attachment count");
    for(const auto mask:desc.colorWriteMasks)if(mask&~VkColorComponentFlags{0xf})
        throw std::invalid_argument("Color write mask contains unknown components");
}
inline VkColorComponentFlags graphicsColorWriteMask(const GraphicsPipelineDesc& desc,std::size_t index) {
    validateGraphicsColorWriteMasks(desc);
    if(index>=desc.colorAttachmentCount)throw std::out_of_range("Color write attachment index");
    return desc.colorWriteMasks.empty()?VkColorComponentFlags{0xf}:desc.colorWriteMasks[index];
}

struct RenderPassAttachmentDesc {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout finalLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool clear = true;
    bool store = true;
    bool isDepth = false;
    // Loading requires defined prior contents and is exclusive with clear.
    bool load = false;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool clearStencil = false;
};

// A single-subpass render pass; every pass in the project fits this shape.
struct RenderPassDesc {
    std::vector<RenderPassAttachmentDesc> attachments;
    // Index into attachments, or -1 when the pass has no depth target.
    std::int32_t depthAttachment = -1;
    // External fragment-read -> attachment-write dependency, used when the
    // pass output is sampled later in the frame.
    bool externalReadDependency = false;
    bool depthReadOnly = false;
    // Explicit dependencies preserve compatibility with an existing pass.
    // An empty list selects the externalReadDependency policy.
    std::vector<VkSubpassDependency> dependencies;
};

inline void validateRenderPassDesc(const RenderPassDesc& desc) {
    if(desc.dependencies.size()>64)throw std::invalid_argument("Render pass dependency count exceeds its bound");
    for(const auto& dependency:desc.dependencies)
        if((dependency.srcSubpass!=0&&dependency.srcSubpass!=VK_SUBPASS_EXTERNAL)
            ||(dependency.dstSubpass!=0&&dependency.dstSubpass!=VK_SUBPASS_EXTERNAL)
            ||(dependency.srcSubpass==VK_SUBPASS_EXTERNAL&&dependency.dstSubpass==VK_SUBPASS_EXTERNAL))
            throw std::invalid_argument("Single-subpass dependency references an invalid subpass");
    if(desc.depthAttachment< -1||(desc.depthAttachment>=0
        &&static_cast<std::size_t>(desc.depthAttachment)>=desc.attachments.size()))
        throw std::invalid_argument("Render pass depth attachment index is invalid");
    for(const auto& attachment:desc.attachments) {
        if(!validSampleCount(attachment.samples)||attachment.samples!=desc.attachments.front().samples)
            throw std::invalid_argument("A subpass requires matching valid attachment sample counts");
        if(attachment.clear&&attachment.load)throw std::invalid_argument("Render pass attachment cannot load and clear");
        if(attachment.load&&attachment.initialLayout==VK_IMAGE_LAYOUT_UNDEFINED)
            throw std::invalid_argument("Loading an attachment requires defined prior contents");
        if (attachment.clearStencil && (!attachment.isDepth || !attachment.clear
            || (attachment.format != VK_FORMAT_D16_UNORM_S8_UINT
                && attachment.format != VK_FORMAT_D24_UNORM_S8_UINT
                && attachment.format != VK_FORMAT_D32_SFLOAT_S8_UINT)))
            throw std::invalid_argument("Clearing stencil requires a cleared depth-stencil attachment");
    }
    if(desc.depthAttachment>=0&&!desc.attachments[static_cast<std::size_t>(desc.depthAttachment)].isDepth)
        throw std::invalid_argument("Render pass depth index must identify a depth attachment");
    if(desc.depthReadOnly) {
        if(desc.depthAttachment<0)throw std::invalid_argument("Read-only depth requires a depth attachment");
        const auto& depth=desc.attachments[static_cast<std::size_t>(desc.depthAttachment)];
        if(!depth.load||depth.clear)throw std::invalid_argument("Read-only depth requires loaded depth contents");
    }
}

struct FramebufferDesc {
    VkRenderPass renderPass = VK_NULL_HANDLE;
    std::vector<VkImageView> attachments;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct RenderPassBeginDesc {
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkExtent2D extent{};
    std::vector<VkClearValue> clearValues;
};

struct QueueFamilyTransfer {
    std::uint32_t source = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t destination = VK_QUEUE_FAMILY_IGNORED;

    void validate() const {
        if ((source == VK_QUEUE_FAMILY_IGNORED) != (destination == VK_QUEUE_FAMILY_IGNORED))
            throw std::invalid_argument("Queue ownership requires a source and a destination family");
    }
};

struct ImageBarrierDesc {
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout newLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::uint32_t mipLevels = 1;
    VkPipelineStageFlags srcStageMask = 0;
    VkPipelineStageFlags dstStageMask = 0;
    VkAccessFlags srcAccessMask = 0;
    VkAccessFlags dstAccessMask = 0;
    VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    std::uint32_t baseMipLevel = 0;
    std::uint32_t layerCount = 1;
    std::uint32_t baseArrayLayer = 0;
    QueueFamilyTransfer ownership{};
};

struct BufferBarrierDesc {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceSize size = VK_WHOLE_SIZE;
    VkPipelineStageFlags srcStageMask = 0;
    VkPipelineStageFlags dstStageMask = 0;
    VkAccessFlags srcAccessMask = 0;
    VkAccessFlags dstAccessMask = 0;
    QueueFamilyTransfer ownership{};
};

inline void validateImageBarrier(const ImageBarrierDesc& barrier) {
    barrier.ownership.validate();
    if ((barrier.srcStageMask == 0) != (barrier.dstStageMask == 0))
        throw std::invalid_argument("Image barrier requires both pipeline stages");
    if (barrier.mipLevels == 0 || barrier.layerCount == 0 || barrier.aspectMask == 0)
        throw std::invalid_argument("Image barrier requires a nonempty subresource range");
    if (barrier.srcStageMask == 0
        && (barrier.srcAccessMask != 0 || barrier.dstAccessMask != 0))
        throw std::invalid_argument("Explicit image access requires pipeline stages");
}

// Per-frame command recording. The engine hands a recorder to scene
// renderers for the duration of one command buffer; renderers never see the
// raw VkCommandBuffer.
class ICommandRecorder {
public:
    virtual ~ICommandRecorder() = default;

    virtual bool supportsDynamicRendering() const noexcept { return false; }
    virtual void beginDynamicRendering(const VkRenderingInfo&) {
        throw std::logic_error("Dynamic rendering is unavailable on this recorder");
    }
    virtual void endDynamicRendering() {
        throw std::logic_error("Dynamic rendering is unavailable on this recorder");
    }
    virtual void beginRenderPass(const RenderPassBeginDesc& desc) = 0;
    virtual void endRenderPass() = 0;
    virtual void setViewport(
        float width, float height, float x = 0.0F, float y = 0.0F) = 0;
    virtual void setScissor(
        VkExtent2D extent, VkOffset2D offset = {}) = 0;

    // Passes using a sub-rectangle or a flipped viewport set their own dynamic state.
    void beginFullExtentPass(const RenderPassBeginDesc& desc) {
        beginRenderPass(desc);
        setViewport(static_cast<float>(desc.extent.width), static_cast<float>(desc.extent.height));
        setScissor(desc.extent);
    }

    virtual void bindComputePipeline(VkPipeline pipeline) = 0;
    virtual void bindComputeDescriptorSet(VkPipelineLayout layout, VkDescriptorSet set) = 0;
    virtual void bindPipeline(VkPipeline pipeline) = 0;
    virtual void bindDescriptorSet(
        VkPipelineLayout layout,
        VkDescriptorSet set) = 0;
    virtual void pushConstants(
        VkPipelineLayout layout,
        VkShaderStageFlags stages,
        std::uint32_t offset,
        const void* data,
        std::uint32_t size) = 0;

    virtual void bindVertexBuffer(VkBuffer buffer, VkDeviceSize offset) = 0;
    virtual void bindVertexStream(std::uint32_t binding,VkBuffer buffer,VkDeviceSize offset) {
        if(binding>=kMaximumVertexBindings||!buffer)throw std::invalid_argument("Invalid vertex stream binding or buffer");
        if(binding!=0)throw std::runtime_error("This recorder does not support additional vertex streams");
        bindVertexBuffer(buffer,offset);
    }
    virtual void bindIndexBuffer(VkBuffer buffer, VkDeviceSize offset) = 0;
    virtual void draw(std::uint32_t vertexCount) = 0;
    virtual void drawIndexed(
        std::uint32_t indexCount,
        std::uint32_t firstIndex,
        std::uint32_t instanceCount = 1,
        std::uint32_t firstInstance = 0) = 0;
    // Buffer must carry INDIRECT_BUFFER usage and be synchronized to
    // DRAW_INDIRECT / INDIRECT_COMMAND_READ before recording this command.
    virtual void drawIndexedIndirect(VkBuffer buffer, VkDeviceSize offset,
                                     std::uint32_t drawCount,
                                     std::uint32_t stride) = 0;
    virtual void dispatch(
        std::uint32_t groupCountX,
        std::uint32_t groupCountY,
        std::uint32_t groupCountZ) = 0;

    virtual void imageBarrier(const ImageBarrierDesc& barrier) = 0;
    virtual void imageBarriers(const ImageBarrierDesc* barriers, std::size_t count) {
        if (count && !barriers) throw std::invalid_argument("Missing image barrier storage");
        if (count > UINT32_MAX) throw std::length_error("Too many image barriers");
        for (std::size_t i = 0; i < count; ++i) imageBarrier(barriers[i]);
    }
    virtual void bufferBarrier(const BufferBarrierDesc& barrier) = 0;
    // Caller-owned storage remains valid through this call. All entries are
    // dependencies at the same command position; fallback preserves order.
    virtual void bufferBarriers(const BufferBarrierDesc* barriers, std::size_t count) {
        if (count && !barriers) throw std::invalid_argument("Missing buffer barrier storage");
        if (count > UINT32_MAX) throw std::length_error("Too many buffer barriers");
        for (std::size_t i = 0; i < count; ++i) bufferBarrier(barriers[i]);
    }
    virtual void clearColorImage(
        VkImage image,
        VkImageLayout layout,
        const VkClearColorValue& color) = 0;
    // Copy color mip 0, layer 0. The render graph owns transitions to both transfer layouts.
    virtual void copyColorImage(VkImage, VkImage, VkExtent2D) {
        throw std::logic_error("Color attachment copies are unavailable");
    }
    virtual void copyImageToBuffer(
        VkImage image,
        VkBuffer buffer,
        VkExtent2D extent) = 0;
    virtual void writeTimestamp(
        VkQueryPool pool,
        std::uint32_t query,
        VkPipelineStageFlagBits stage) = 0;
    virtual void copyDepthImageToBuffer(VkImage,VkBuffer,VkExtent2D) {
        throw std::logic_error("Depth attachment readback is unavailable");
    }
    // A contiguous descriptor table starts at set zero. The input is borrowed
    // only for this call. Single-set recorders must reject wider layouts.
    virtual void bindGraphicsDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                            std::uint32_t count) {
        if (count != 1 || !sets || !layout || !*sets)
            throw std::logic_error("Graphics descriptor tables are unavailable");
        bindDescriptorSet(layout, *sets);
    }
    virtual void bindComputeDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                           std::uint32_t count) {
        if (count != 1 || !sets || !layout || !*sets)
            throw std::logic_error("Compute descriptor tables are unavailable");
        bindComputeDescriptorSet(layout, *sets);
    }
};

// Device-level resource operations. Scene renderers create all GPU objects
// through this interface so a recording backend can host them in tests.
class IRhi {
public:
    virtual ~IRhi() = default;

    virtual IGpuAllocator& allocator() = 0;
    virtual bool supportsSampledImage(VkFormat format,bool linearFilter) const = 0;
    virtual bool supportsStorageImage(VkFormat) const {return false;}
    virtual bool supportsImage(const VkImageCreateInfo&) const { return false; }
    virtual bool supportsSampledImageViewMapping() const noexcept {return false;}
    virtual VkImageView createMappedSampledImageView(VkImage image,VkFormat format,
            std::uint32_t mipLevels,const VkComponentMapping& mapping) {
        if(mapping.r!=VK_COMPONENT_SWIZZLE_IDENTITY||mapping.g!=VK_COMPONENT_SWIZZLE_IDENTITY
            ||mapping.b!=VK_COMPONENT_SWIZZLE_IDENTITY||mapping.a!=VK_COMPONENT_SWIZZLE_IDENTITY)
            throw std::runtime_error("Sampled image component mapping is unavailable");
        return createImageView(image,format,VK_IMAGE_ASPECT_COLOR_BIT,mipLevels);
    }

    // One-shot upload helpers. Each submits and waits internally; call only
    // during load, never per frame.
    virtual void copyBuffer(
        const GpuBuffer& source,
        const GpuBuffer& destination,
        VkDeviceSize size) = 0;
    // Upload transitions into shader-read layout make the written image
    // visible to every supported shader consumer on the upload queue.
    virtual void transitionImageLayout(
        const GpuImage& image,
        VkImageLayout oldLayout,
        VkImageLayout newLayout,
        std::uint32_t mipLevels) = 0;
    // Tightly packed mip-major texels, then array layers and Z slices.
    // Volume depth comes from the destination allocation and shrinks per mip.
    virtual void copyBufferToImage(
        const GpuBuffer& source,
        const GpuImage& destination,
        std::uint32_t width,
        std::uint32_t height,
        std::uint32_t mipLevels = 1, std::uint32_t bytesPerTexel = 4) = 0;
    virtual void clearImage(const GpuImage& image) = 0;
    virtual void generateMipmaps(
        const GpuImage& image,
        VkFormat format,
        std::uint32_t width,
        std::uint32_t height,
        std::uint32_t mipLevels) = 0;

    virtual VkImageView createImageView(
        VkImage image,
        VkFormat format,
        VkImageAspectFlags aspect,
        std::uint32_t mipLevels,
        std::uint32_t baseMipLevel = 0,
        VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D,
        std::uint32_t arrayLayers = 1) = 0;
    virtual void destroyImageView(VkImageView view) = 0;
    virtual VkSampler createSampler(const SamplerDesc& desc) = 0;
    virtual void destroySampler(VkSampler sampler) = 0;
    virtual void executeOneShot(
        const std::function<void(ICommandRecorder&)>& record) = 0;

    virtual VkShaderModule createShaderModule(
        const std::vector<char>& code) = 0;
    virtual void destroyShaderModule(VkShaderModule shader) = 0;
    virtual VkPipelineLayout createPipelineLayout(
        VkDescriptorSetLayout setLayout,
        const PushConstantRangeDesc* pushConstants) = 0;
    virtual void destroyPipelineLayout(VkPipelineLayout layout) = 0;
    virtual VkPipeline createComputePipeline(const ComputePipelineDesc& desc) = 0;
    virtual VkPipeline createGraphicsPipeline(
        const GraphicsPipelineDesc& desc) = 0;
    virtual void destroyPipeline(VkPipeline pipeline) = 0;

    virtual VkDescriptorSetLayout createDescriptorSetLayout(
        const std::vector<DescriptorBindingDesc>& bindings) = 0;
    virtual void destroyDescriptorSetLayout(VkDescriptorSetLayout layout) = 0;
    virtual VkDescriptorPool createDescriptorPool(
        const DescriptorPoolDesc& desc) = 0;
    virtual void destroyDescriptorPool(VkDescriptorPool pool) = 0;
    virtual std::vector<VkDescriptorSet> allocateDescriptorSets(
        VkDescriptorPool pool,
        VkDescriptorSetLayout layout,
        std::uint32_t count) = 0;
    virtual void writeDescriptorImage(const DescriptorImageWrite& write) = 0;
    virtual void writeDescriptorImageArray(
        const DescriptorImageArrayWrite& write) = 0;
    virtual void writeDescriptorBuffer(
        const DescriptorBufferWrite& write) = 0;

    virtual VkRenderPass createRenderPass(const RenderPassDesc& desc) = 0;
    virtual void destroyRenderPass(VkRenderPass renderPass) = 0;
    virtual VkFramebuffer createFramebuffer(const FramebufferDesc& desc) = 0;
    virtual void destroyFramebuffer(VkFramebuffer framebuffer) = 0;
    virtual VkSampleCountFlags imageSampleCounts(VkFormat,VkImageUsageFlags) const {return VK_SAMPLE_COUNT_1_BIT;}
    virtual bool supportsSampleShading() const noexcept {return false;}
    virtual bool supportsExactDepthBias() const noexcept {return false;}
    // Read-only storage buffers used by a fragment stage, including set capacity.
    virtual bool supportsFragmentStorageBuffers(VkDeviceSize,std::uint32_t=1) const {return false;}

    // The owner covers every resource used by the recorded commands. A backend
    // that can return before completion must retain it until safe retirement.
    // The synchronous recording mock consumes it entirely within this call.
    virtual void executeOwnedOneShot(
        std::shared_ptr<void> owner,
        const std::function<void(ICommandRecorder&)>& record) {
        if (!owner) throw std::invalid_argument("Missing one-shot owner");
        executeOneShot(record);
    }
    virtual VkPipelineLayout createPipelineLayoutForSets(const VkDescriptorSetLayout* layouts,
                                                          std::uint32_t count, const PushConstantRangeDesc* push) {
        if (count > 1 || (count && (!layouts || !*layouts)))
            throw std::logic_error("Multiple descriptor layouts are unavailable");
        return createPipelineLayout(count ? layouts[0] : VK_NULL_HANDLE, push);
    }
};

}  // namespace azurerender::rhi
