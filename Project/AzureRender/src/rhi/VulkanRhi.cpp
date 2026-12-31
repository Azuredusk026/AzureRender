#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanLocalReadPass.hpp"
#include "rhi/VulkanSpecialization.hpp"
#include "rhi/VulkanPipelineCache.hpp"
#include <cstdio>
#include <limits>

#include "rhi/VulkanResult.hpp"
#include "rhi/VulkanMipmaps.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>
#include <unordered_set>
#include <iterator>

namespace azurerender::rhi {

namespace {
std::int64_t checkpointTimeMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

VulkanRhi::VulkanRhi(
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    VkQueue graphicsQueue,
    VkCommandPool commandPool,
    GpuAllocator& allocator,
    const VulkanRhiOptions& options)
    : device_(device),
      physicalDevice_(physicalDevice),
      graphicsQueue_(graphicsQueue),
      commandPool_(commandPool),
      samplerAnisotropyEnabled_(options.enabledFeatures.samplerAnisotropy == VK_TRUE),
      allocator_(&allocator),
      pipelineInspection_(options.pipelineInspection),
      sampleShadingEnabled_(options.enabledFeatures.sampleRateShading == VK_TRUE),
      exactDepthBiasEnabled_(options.exactDepthBiasEnabled),
      pipelineCache_(options.pipelineCache),
      emptyCacheAtStartup_(pipelineCache_ && options.loadedCacheBytes == 0),
      shaderFloatControls2Enabled_(options.shaderFloatControls2Enabled),
      dynamicRendering_(DynamicRenderingCommands::load(device, options.dynamicRenderingEnabled)) {
    if (physicalDevice_) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
        limits_ = properties.limits;
        cacheFeedbackEnabled_ = pipelineCache_ && properties.apiVersion >= VK_API_VERSION_1_3;
    }
}

VulkanRhi::CacheUsage VulkanRhi::pipelineCacheUsage() const noexcept {
    return {cacheRequests_.load(), cacheHits_.load(), cacheFeedback_.load(), graphicsRequests_.load(),
            computeRequests_.load(), localReadRequests_.load(), creationNs_.load()};
}

void VulkanRhi::notePipelineCache(const VkPipelineCreationFeedback& feedback, Creation kind,
                                  std::chrono::steady_clock::time_point start) noexcept {
    if (!pipelineCache_) return;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    creationNs_.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count(),
                          std::memory_order_relaxed);
    auto& counter = kind == Creation::Graphics ? graphicsRequests_ :
                    kind == Creation::Compute ? computeRequests_ : localReadRequests_;
    counter.fetch_add(1, std::memory_order_relaxed);
    cacheRequests_.fetch_add(1, std::memory_order_relaxed);
    if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) {
        cacheFeedback_.fetch_add(1, std::memory_order_relaxed);
        if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)
            cacheHits_.fetch_add(1, std::memory_order_relaxed);
    }
}

void VulkanRhi::enablePipelineCacheCheckpoints(VulkanPipelineCache& owner, std::chrono::milliseconds interval) {
    if (!pipelineCache_ || owner.handle() != pipelineCache_ || interval.count() <= 0 ||
        interval > std::chrono::hours(24))
        throw std::invalid_argument("Invalid pipeline cache checkpoint owner or interval");
    if (checkpointOwner_ || cacheRequests_.load())
        throw std::logic_error("Configure pipeline cache checkpoints once before creation");
    checkpointInterval_ = interval;
    nextCheckpointMs_.store(checkpointTimeMs() + interval.count());
    checkpointOwner_ = &owner;
}

void VulkanRhi::checkpointAfterMiss(const VkPipelineCreationFeedback& feedback) noexcept {
    if ((feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) &&
        (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) return;
    auto due = nextCheckpointMs_.load();
    if (checkpointTimeMs() < due ||
        !nextCheckpointMs_.compare_exchange_strong(due, (std::numeric_limits<std::int64_t>::max)())) return;
    // Drain both kinds of creation before reading driver data. No reader
    // upgrades its lock, and other workers cannot queue duplicate snapshots.
    try {
        const std::unique_lock<std::shared_mutex> exclusive(checkpointMutex_);
        const auto usage = pipelineCacheUsage();
        const bool saved = checkpointOwner_->flush();
        const auto& stats = checkpointOwner_->statistics();
        std::fprintf(stderr, "Pipeline cache checkpoint: requests=%llu hits=%llu bytes=%llu state=%s\n",
            static_cast<unsigned long long>(usage.requests), static_cast<unsigned long long>(usage.hits),
            static_cast<unsigned long long>(saved ? stats.writtenBytes : 0), stats.writeState.c_str());
        std::fflush(stderr);
    } catch (...) {
        // A failed optional snapshot must not invalidate a created pipeline.
        std::fputs("Pipeline cache checkpoint unavailable\n", stderr);
    }
    nextCheckpointMs_.store(checkpointTimeMs() + checkpointInterval_.count());
}

DynamicRenderingCommands DynamicRenderingCommands::load(VkDevice device, bool enabled) {
    if (!enabled) return {};
    DynamicRenderingCommands commands;
    commands.begin = reinterpret_cast<PFN_vkCmdBeginRendering>(vkGetDeviceProcAddr(device, "vkCmdBeginRenderingKHR"));
    commands.end = reinterpret_cast<PFN_vkCmdEndRendering>(vkGetDeviceProcAddr(device, "vkCmdEndRenderingKHR"));
    if (!commands.begin || !commands.end) {
        commands.begin = reinterpret_cast<PFN_vkCmdBeginRendering>(vkGetDeviceProcAddr(device, "vkCmdBeginRendering"));
        commands.end = reinterpret_cast<PFN_vkCmdEndRendering>(vkGetDeviceProcAddr(device, "vkCmdEndRendering"));
    }
    if (!commands.begin || !commands.end) throw std::runtime_error("Enabled dynamic rendering commands unavailable");
    return commands;
}
namespace {
std::mutex& pipelineInspectionMutex() {
    static std::mutex mutex;
    return mutex;
}
}

using azurerender::rhi::vkCheck;

namespace {
struct OneShotOps {
    VkDevice device;
    VkCommandPool pool;
    VkQueue queue;

    VkResult allocate(VkCommandBuffer& cmd) const noexcept {
        VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        info.commandPool = pool;
        info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        info.commandBufferCount = 1;
        return vkAllocateCommandBuffers(device, &info, &cmd);
    }
    VkResult begin(VkCommandBuffer cmd) const noexcept {
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        return vkBeginCommandBuffer(cmd, &info);
    }
    VkResult end(VkCommandBuffer cmd) const noexcept { return vkEndCommandBuffer(cmd); }
    VkResult submit(VkCommandBuffer cmd) const noexcept {
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount = 1;
        info.pCommandBuffers = &cmd;
        return vkQueueSubmit(queue, 1, &info, VK_NULL_HANDLE);
    }
    VkResult wait() const noexcept { return vkQueueWaitIdle(queue); }
    VkResult waitDevice() const noexcept { return vkDeviceWaitIdle(device); }
    void free(VkCommandBuffer cmd) const noexcept {
        vkFreeCommandBuffers(device, pool, 1, &cmd);
    }
    void report(VkResult deviceIdle, VkResult completion) const noexcept {
        std::fprintf(stderr, "Vulkan one-shot shutdown: device=%d completion=%d\n",
                     static_cast<int>(deviceIdle), static_cast<int>(completion));
    }
    [[noreturn]] void fatal(const char* label, VkResult first, VkResult last) const noexcept {
        std::fprintf(stderr, "Unrecoverable Vulkan one-shot %s: outstanding work, "
                     "no transferable owner, waits=%d,%d\n", label,
                     static_cast<int>(first), static_cast<int>(last));
        std::fflush(stderr);
        std::terminate();
    }
};
} // namespace

VulkanRhi::~VulkanRhi() {
    // Standalone backends are destroyed before their borrowed command pool.
    if (oneShot_.pending()) retireOneShotBeforePoolDestroy(vkDeviceWaitIdle(device_));
}

void VulkanRhi::retireOneShotBeforePoolDestroy(VkResult deviceIdle) noexcept {
    OneShotOps ops{device_, commandPool_, graphicsQueue_};
    oneShot_.beforePoolDestroy(ops, deviceIdle);
}

void VulkanRhi::runOneShot(
    const char* label,
    const std::function<void(VkCommandBuffer)>& record,
    std::shared_ptr<void> owner) {
    OneShotOps ops{device_, commandPool_, graphicsQueue_};
    oneShot_.run(ops, label, std::move(owner), record);
}

void VulkanRhi::executeOwnedOneShot(
    std::shared_ptr<void> owner,
    const std::function<void(ICommandRecorder&)>& record) {
    if (!owner) throw std::invalid_argument("Missing one-shot owner");
    runOneShot("executeOwnedOneShot", [&](VkCommandBuffer cmd) {
        VulkanCommandRecorder recorder(cmd, false, dynamicRendering_);
        record(recorder);
    }, std::move(owner));
}

void VulkanRhi::copyBuffer(
    const GpuBuffer& source,
    const GpuBuffer& destination,
    const VkDeviceSize size) {
    runOneShot("copyBuffer", [&](VkCommandBuffer commandBuffer) {
        const VkBufferCopy region{0, 0, size};
        vkCmdCopyBuffer(
            commandBuffer, source.buffer, destination.buffer, 1, &region);
    });
}

void VulkanRhi::transitionImageLayout(
    const GpuImage& image,
    const VkImageLayout oldLayout,
    const VkImageLayout newLayout,
    const std::uint32_t mipLevels) {
    runOneShot("transitionImageLayout", [&](VkCommandBuffer commandBuffer) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image.image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = mipLevels;
        barrier.subresourceRange.layerCount = image.arrayLayers;

        VkPipelineStageFlags sourceStage = 0;
        VkPipelineStageFlags destinationStage = 0;
        if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED
            && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (
            oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
            && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            destinationStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        } else {
            throw std::runtime_error("Unsupported image layout transition");
        }

        vkCmdPipelineBarrier(
            commandBuffer,
            sourceStage,
            destinationStage,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &barrier);
    });
}

bool VulkanRhi::supportsSampledImage(VkFormat format,bool linearFilter) const {
    VkFormatProperties properties{};vkGetPhysicalDeviceFormatProperties(physicalDevice_,format,&properties);
    const VkFormatFeatureFlags required=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT|(linearFilter?VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT:0);
    return (properties.optimalTilingFeatures&required)==required;
}
bool VulkanRhi::supportsStorageImage(VkFormat format) const {
    if(format==VK_FORMAT_UNDEFINED)return false;
    VkFormatProperties properties{};vkGetPhysicalDeviceFormatProperties(physicalDevice_,format,&properties);
    return (properties.optimalTilingFeatures&VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)!=0;
}
VkSampleCountFlags VulkanRhi::imageSampleCounts(VkFormat format,VkImageUsageFlags usage) const {
    if(format==VK_FORMAT_UNDEFINED||!usage)return 0;
    VkImageFormatProperties properties{};
    const auto result=vkGetPhysicalDeviceImageFormatProperties(physicalDevice_,format,VK_IMAGE_TYPE_2D,
        VK_IMAGE_TILING_OPTIMAL,usage,0,&properties);
    if(result==VK_ERROR_FORMAT_NOT_SUPPORTED)return 0;
    vkCheck(result,"vkGetPhysicalDeviceImageFormatProperties");return properties.sampleCounts;
}
void VulkanRhi::copyBufferToImage(
    const GpuBuffer& source,
    const GpuImage& destination,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t mipLevels, const std::uint32_t bytesPerTexel) {
    runOneShot("copyBufferToImage", [&](VkCommandBuffer commandBuffer) {
        std::vector<VkBufferImageCopy> regions;
        VkDeviceSize offset=0;unsigned w=width,h=height,d=destination.depth;
        for(unsigned level=0;level<mipLevels;++level){
        VkBufferImageCopy region{};region.bufferOffset=offset;region.imageSubresource.mipLevel=level;
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = destination.arrayLayers;
        region.imageExtent = {w, h, d};
        regions.push_back(region);offset+=VkDeviceSize(w)*h*d*bytesPerTexel*destination.arrayLayers;
        w=std::max(w/2,1U);h=std::max(h/2,1U);d=std::max(d/2,1U);
        }
        vkCmdCopyBufferToImage(
            commandBuffer,
            source.buffer,
            destination.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            static_cast<unsigned>(regions.size()),
            regions.data());
    });
}

void VulkanRhi::clearImage(const GpuImage& image) {
    runOneShot("clearImage", [&](VkCommandBuffer commandBuffer) {
        const VkClearColorValue clear{{0.0F, 0.0F, 0.0F, 1.0F}};
        VkImageSubresourceRange range{};
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = image.arrayLayers;
        vkCmdClearColorImage(
            commandBuffer,
            image.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            &clear,
            1,
            &range);
    });
}

void VulkanRhi::generateMipmaps(
    const GpuImage& image,
    const VkFormat format,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t mipLevels) {
    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(
        physicalDevice_, format, &formatProperties);
    if (!(formatProperties.optimalTilingFeatures
          & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        throw std::runtime_error(
            "Texture image format does not support linear blitting");
    }

    runOneShot("generateMipmaps", [&](VkCommandBuffer commandBuffer) {
        recordMipmaps(commandBuffer, image, width, height, mipLevels);
    });
}

void recordMipmaps(VkCommandBuffer commandBuffer, const GpuImage& image,
                   std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels) {
        std::int32_t mipWidth = static_cast<std::int32_t>(width);
        std::int32_t mipHeight = static_cast<std::int32_t>(height);
        for (std::uint32_t level = 1; level < mipLevels; ++level) {
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image.image;
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.baseMipLevel = level - 1;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = image.arrayLayers;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(
                commandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                0,
                nullptr,
                0,
                nullptr,
                1,
                &barrier);

            VkImageBlit blit{};
            blit.srcOffsets[0] = {0, 0, 0};
            blit.srcOffsets[1] = {mipWidth, mipHeight, 1};
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = level - 1;
            blit.srcSubresource.baseArrayLayer = 0;
            blit.srcSubresource.layerCount = image.arrayLayers;
            blit.dstOffsets[0] = {0, 0, 0};
            blit.dstOffsets[1] = {
                mipWidth > 1 ? mipWidth / 2 : 1,
                mipHeight > 1 ? mipHeight / 2 : 1,
                1};
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = level;
            blit.dstSubresource.baseArrayLayer = 0;
            blit.dstSubresource.layerCount = image.arrayLayers;
            vkCmdBlitImage(
                commandBuffer,
                image.image,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                image.image,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                1,
                &blit,
                VK_FILTER_LINEAR);

            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(
                commandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                0,
                0,
                nullptr,
                0,
                nullptr,
                1,
                &barrier);
            if (mipWidth > 1) {
                mipWidth /= 2;
            }
            if (mipHeight > 1) {
                mipHeight /= 2;
            }
        }

        VkImageMemoryBarrier lastBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        lastBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        lastBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        lastBarrier.image = image.image;
        lastBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        lastBarrier.subresourceRange.baseMipLevel = mipLevels - 1;
        lastBarrier.subresourceRange.levelCount = 1;
        lastBarrier.subresourceRange.layerCount = image.arrayLayers;
        lastBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        lastBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        lastBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        lastBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(
            commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            0,
            0,
            nullptr,
            0,
            nullptr,
            1,
            &lastBarrier);
}

bool VulkanRhi::supportsImage(const VkImageCreateInfo& image) const {
    const auto& extent = image.extent;
    if (!physicalDevice_ || image.sType != VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO || image.pNext
        || !image.usage || image.format == VK_FORMAT_UNDEFINED || !image.mipLevels
        || !image.arrayLayers || !image.samples || !extent.width || !extent.height || !extent.depth)
        return false;
    switch (image.imageType) {
    case VK_IMAGE_TYPE_1D: if (extent.height != 1 || extent.depth != 1) return false; break;
    case VK_IMAGE_TYPE_2D: if (extent.depth != 1) return false; break;
    case VK_IMAGE_TYPE_3D: if (image.arrayLayers != 1) return false; break;
    default: return false;
    }
    VkImageFormatProperties limits{};
    if (vkGetPhysicalDeviceImageFormatProperties(physicalDevice_, image.format, image.imageType,
          image.tiling, image.usage, image.flags, &limits) != VK_SUCCESS)
        return false;
    return extent.width <= limits.maxExtent.width && extent.height <= limits.maxExtent.height
        && extent.depth <= limits.maxExtent.depth && image.mipLevels <= limits.maxMipLevels
        && image.arrayLayers <= limits.maxArrayLayers && (limits.sampleCounts & image.samples) != 0;
}

VkImageView VulkanRhi::createImageView(
    const VkImage image,
    const VkFormat format,
    const VkImageAspectFlags aspect,
    const std::uint32_t mipLevels,
    const std::uint32_t baseMipLevel,
    const VkImageViewType viewType,
    const std::uint32_t arrayLayers) {
    VkImageViewCreateInfo createInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    createInfo.image = image;
    createInfo.viewType = viewType;
    createInfo.format = format;
    createInfo.subresourceRange.aspectMask = aspect;
    createInfo.subresourceRange.baseMipLevel = baseMipLevel;
    createInfo.subresourceRange.levelCount = std::max(mipLevels, 1U);
    createInfo.subresourceRange.layerCount = arrayLayers;

    VkImageView imageView = VK_NULL_HANDLE;
    vkCheck(
        vkCreateImageView(device_, &createInfo, nullptr, &imageView),
        "vkCreateImageView");
    return imageView;
}

void VulkanRhi::destroyImageView(const VkImageView view) {
    vkDestroyImageView(device_, view, nullptr);
}

VkSampler VulkanRhi::createSampler(const SamplerDesc& desc) {
    if (!desc.validBorderColor()) throw std::invalid_argument("Unsupported sampler border colour");
    if(!std::isfinite(desc.mipLodBias))throw std::invalid_argument("Sampler mip bias must be finite");
    if((desc.filter!=VK_FILTER_LINEAR&&desc.filter!=VK_FILTER_NEAREST)
        ||(desc.effectiveMagFilter()!=VK_FILTER_LINEAR&&desc.effectiveMagFilter()!=VK_FILTER_NEAREST))
        throw std::invalid_argument("Unsupported sampler filter");
    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = desc.effectiveMagFilter();
    samplerInfo.minFilter = desc.filter;
    samplerInfo.addressModeU = desc.addressU;
    samplerInfo.addressModeV = desc.addressV;
    samplerInfo.addressModeW = desc.addressW;
    samplerInfo.borderColor = desc.borderColor;
    samplerInfo.mipmapMode = desc.mipmapLinear
        ? VK_SAMPLER_MIPMAP_MODE_LINEAR
        : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.maxLod = desc.maxLod;
    samplerInfo.mipLodBias = std::clamp(desc.mipLodBias, -limits_.maxSamplerLodBias, limits_.maxSamplerLodBias);
    if (samplerAnisotropyEnabled_ && desc.maxAnisotropy > 1.0F) {
        samplerInfo.anisotropyEnable = VK_TRUE;
        samplerInfo.maxAnisotropy = std::min(desc.maxAnisotropy, limits_.maxSamplerAnisotropy);
    }
    VkSampler sampler = VK_NULL_HANDLE;
    vkCheck(
        vkCreateSampler(device_, &samplerInfo, nullptr, &sampler),
        "vkCreateSampler");
    return sampler;
}

void VulkanRhi::destroySampler(const VkSampler sampler) {
    vkDestroySampler(device_, sampler, nullptr);
}

void VulkanRhi::executeOneShot(
    const std::function<void(ICommandRecorder&)>& record) {
    runOneShot("executeOneShot", [&](VkCommandBuffer commandBuffer) {
        VulkanCommandRecorder recorder(commandBuffer, false, dynamicRendering_);
        record(recorder);
    });
}

VkShaderModule VulkanRhi::createShaderModule(
    const std::vector<char>& code) {
    VkShaderModuleCreateInfo createInfo{
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    VkShaderModule shaderModule = VK_NULL_HANDLE;
    vkCheck(
        vkCreateShaderModule(device_, &createInfo, nullptr, &shaderModule),
        "vkCreateShaderModule");
    return shaderModule;
}

void VulkanRhi::destroyShaderModule(const VkShaderModule shader) {
    vkDestroyShaderModule(device_, shader, nullptr);
}

VkPipelineLayout VulkanRhi::createPipelineLayout(
    const VkDescriptorSetLayout setLayout,
    const PushConstantRangeDesc* pushConstants) {
    return createPipelineLayoutForSets(&setLayout, setLayout ? 1U : 0U, pushConstants);
}

VkPipelineLayout VulkanRhi::createPipelineLayoutForSets(const VkDescriptorSetLayout* layouts, std::uint32_t count,
                                                         const PushConstantRangeDesc* pushConstants) {
    if (count && (!layouts || std::any_of(layouts, layouts + count, [](auto layout) { return !layout; })))
        throw std::invalid_argument("An active descriptor layout is missing");
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = count;
    layoutInfo.pSetLayouts = layouts;
    VkPushConstantRange pushConstantRange{};
    if (pushConstants != nullptr && pushConstants->size > 0) {
        pushConstantRange.stageFlags = pushConstants->stages;
        pushConstantRange.size = pushConstants->size;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &pushConstantRange;
    }
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    vkCheck(
        vkCreatePipelineLayout(
            device_, &layoutInfo, nullptr, &pipelineLayout),
        "vkCreatePipelineLayout");
    return pipelineLayout;
}

void VulkanRhi::destroyPipelineLayout(const VkPipelineLayout layout) {
    vkDestroyPipelineLayout(device_, layout, nullptr);
}

VkPipeline VulkanRhi::createComputePipeline(const ComputePipelineDesc& desc) {
    const VulkanSpecialization specialization(desc.specialization);
    if (!desc.shader || !desc.layout) throw std::invalid_argument("Compute pipeline requires shader and layout");
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.flags=pipelineInspection_?pipelineInspection_->creationFlags():0;
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = desc.shader;
    info.stage.pName = "main";
    info.stage.pSpecializationInfo=specialization.get();
    info.layout = desc.layout;
    VkPipelineCreationFeedback feedback{};VkPipelineCreationFeedbackCreateInfo cacheFeedback{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};cacheFeedback.pPipelineCreationFeedback=&feedback;
    if(cacheFeedbackEnabled_)info.pNext=&cacheFeedback;
    VkPipeline pipeline = VK_NULL_HANDLE;
    std::shared_lock<std::shared_mutex> creationLock(checkpointMutex_, std::defer_lock);
    if (checkpointOwner_) creationLock.lock();
    const auto start = std::chrono::steady_clock::now();
    vkCheck(vkCreateComputePipelines(device_, pipelineCache_, 1, &info, nullptr, &pipeline), "vkCreateComputePipelines");
    notePipelineCache(feedback, Creation::Compute, start);
    if (checkpointOwner_) {
        creationLock.unlock();
        checkpointAfterMiss(feedback);
    }
    if (pipelineInspection_) {
        const std::lock_guard<std::mutex> lock(pipelineInspectionMutex());
        pipelineInspection_->inspect(pipeline,info.flags);
    }
    return pipeline;
}
void VulkanCommandRecorder::bindComputePipeline(VkPipeline pipeline) {
    if (exclusiveRecording_ && boundComputePipeline_ == pipeline) return;
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    boundComputePipeline_ = pipeline;
}
void VulkanCommandRecorder::bindComputeDescriptorSet(VkPipelineLayout layout, VkDescriptorSet set) {
    bindComputeDescriptorSets(layout, &set, 1);
}

void VulkanCommandRecorder::bindComputeDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                                        std::uint32_t count) {
    if (!layout || !count || !sets || std::any_of(sets, sets + count, [](auto set) { return !set; }))
        throw std::invalid_argument("Incomplete compute descriptor table");
    if (exclusiveRecording_ && !computeSets_.changed(layout, sets, count)) return;
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, count, sets, 0, nullptr);
}

VkPipeline VulkanRhi::createGraphicsPipeline(
    const GraphicsPipelineDesc& desc) {
    validateDynamicAttachments(desc, dynamicRendering_.begin != nullptr);
    const auto vertexBindings=resolveGraphicsVertexBindings(desc);
    for(const auto& attribute:desc.vertexAttributes) {
        VkFormatProperties properties{};vkGetPhysicalDeviceFormatProperties(physicalDevice_,attribute.format,&properties);
        if(!(properties.bufferFeatures&VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT))
            throw std::runtime_error("Vertex input format is unavailable on this device");
    }
    const VulkanSpecialization vertexSpecialization(desc.vertexSpecialization);
    const VulkanSpecialization fragmentSpecialization(desc.fragmentSpecialization);
    validateGraphicsColorWriteMasks(desc);
    validateGraphicsMultisampling(desc);
    if(desc.depthBiasExact&&!desc.depthBias)throw std::invalid_argument("Exact depth bias requires enabled depth bias");
    if(desc.depthBiasExact&&!supportsExactDepthBias())throw std::runtime_error("Exact depth bias is unavailable on this backend");
    if(desc.minSampleShading>0&&!supportsSampleShading())
        throw std::runtime_error("Sample shading is unavailable on this backend");
    {
        std::lock_guard<std::mutex> lock(renderPassMutex_);
        const auto pass=renderPassSamples_.find(desc.renderPass);
        if(pass!=renderPassSamples_.end()&&pass->second!=desc.rasterizationSamples)
            throw std::invalid_argument("Pipeline and render pass sample counts must match");
    }
    VkPipelineShaderStageCreateInfo vertexStage{
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    vertexStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertexStage.module = desc.vertexShader;
    vertexStage.pName = "main";
    vertexStage.pSpecializationInfo=vertexSpecialization.get();
    VkPipelineShaderStageCreateInfo fragmentStage{
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    fragmentStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragmentStage.module = desc.fragmentShader;
    fragmentStage.pName = "main";
    fragmentStage.pSpecializationInfo=fragmentSpecialization.get();
    const std::array shaderStages = {vertexStage, fragmentStage};

    std::vector<VkVertexInputBindingDescription> bindingDescriptions;
    bindingDescriptions.reserve(vertexBindings.size());
    for(const auto& binding:vertexBindings)bindingDescriptions.push_back({binding.binding,binding.stride,binding.inputRate});
    std::vector<VkVertexInputAttributeDescription> attributes(
        desc.vertexAttributes.size());
    for (std::size_t index = 0; index < desc.vertexAttributes.size(); ++index) {
        attributes[index] = {
            desc.vertexAttributes[index].location,
            desc.vertexAttributes[index].binding,
            desc.vertexAttributes[index].format,
            desc.vertexAttributes[index].offset,
        };
    }
    VkPipelineVertexInputStateCreateInfo vertexInput{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (!bindingDescriptions.empty()) {
        vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindingDescriptions.size());
        vertexInput.pVertexBindingDescriptions = bindingDescriptions.data();
        vertexInput.vertexAttributeDescriptionCount =
            static_cast<std::uint32_t>(attributes.size());
        vertexInput.pVertexAttributeDescriptions = attributes.data();
    }

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewportState{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rasterizer{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = desc.cullMode;
    rasterizer.frontFace = desc.frontFace;
    rasterizer.lineWidth = 1.0F;
    VkDepthBiasRepresentationInfoEXT biasRepresentation{VK_STRUCTURE_TYPE_DEPTH_BIAS_REPRESENTATION_INFO_EXT};
    if(desc.depthBiasExact){
        biasRepresentation.depthBiasRepresentation=VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT;
        biasRepresentation.depthBiasExact=VK_TRUE;rasterizer.pNext=&biasRepresentation;
    }
    if (desc.depthBias) {
        rasterizer.depthBiasEnable = VK_TRUE;
        rasterizer.depthBiasConstantFactor = desc.depthBiasConstant;
        rasterizer.depthBiasSlopeFactor = desc.depthBiasSlope;
    }
    VkPipelineMultisampleStateCreateInfo multisampling{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisampling.rasterizationSamples = desc.rasterizationSamples;
    multisampling.sampleShadingEnable = desc.minSampleShading>0?VK_TRUE:VK_FALSE;
    multisampling.minSampleShading = desc.minSampleShading;
    VkPipelineDepthStencilStateCreateInfo depthStencil{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depthStencil.depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
    depthStencil.depthWriteEnable = desc.depthWrite ? VK_TRUE : VK_FALSE;
    depthStencil.depthCompareOp = desc.depthCompare;
    if (desc.stencil) {
        depthStencil.stencilTestEnable = VK_TRUE;
        depthStencil.front = depthStencil.back = *desc.stencil;
    }

    std::vector<VkPipelineColorBlendAttachmentState> colorBlendAttachments(
        desc.colorAttachmentCount);
    for (std::size_t index=0;index<colorBlendAttachments.size();++index) {
        auto& attachment=colorBlendAttachments[index];
        attachment.colorWriteMask = graphicsColorWriteMask(desc,index);
        if (desc.alphaBlend && attachment.colorWriteMask != 0) {
            if(index==0&&desc.primaryColorBlend==PrimaryColorBlend::Additive) {
                attachment.blendEnable=VK_TRUE;
                attachment.srcColorBlendFactor=desc.premultipliedAlpha?VK_BLEND_FACTOR_ONE:VK_BLEND_FACTOR_SRC_ALPHA;
                attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
                attachment.colorBlendOp=VK_BLEND_OP_ADD;
                attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
                attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
                attachment.alphaBlendOp=VK_BLEND_OP_ADD;
                continue;
            }
            if(desc.primaryColorBlend==PrimaryColorBlend::Multiply) {
                if(index!=0) {attachment.colorWriteMask=0;continue;}
                attachment.blendEnable=VK_TRUE;
                attachment.srcColorBlendFactor=VK_BLEND_FACTOR_ZERO;
                attachment.dstColorBlendFactor=VK_BLEND_FACTOR_SRC_COLOR;
                attachment.colorBlendOp=VK_BLEND_OP_ADD;
                attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
                attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
                attachment.alphaBlendOp=VK_BLEND_OP_ADD;
                continue;
            }
            attachment.blendEnable = VK_TRUE;
            attachment.srcColorBlendFactor = desc.premultipliedAlpha ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
            attachment.dstColorBlendFactor =
                VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.colorBlendOp = VK_BLEND_OP_ADD;
            attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            attachment.dstAlphaBlendFactor =
                VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.alphaBlendOp = VK_BLEND_OP_ADD;
        }
    }
    VkPipelineColorBlendStateCreateInfo colorBlending{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    colorBlending.attachmentCount =
        static_cast<std::uint32_t>(colorBlendAttachments.size());
    colorBlending.pAttachments =
        colorBlendAttachments.empty() ? nullptr : colorBlendAttachments.data();
    const std::array dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
    VkPipelineDynamicStateCreateInfo dynamicState{
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamicState.dynamicStateCount =
        static_cast<std::uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo pipelineInfo{
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipelineInfo.stageCount = desc.fragmentShader == VK_NULL_HANDLE ? 1U : 2U;
    pipelineInfo.pStages = shaderStages.data();
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = desc.layout;
    pipelineInfo.renderPass = desc.renderPass;
    pipelineInfo.subpass = 0;
    pipelineInfo.flags=pipelineInspection_?pipelineInspection_->creationFlags():0;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    if (desc.dynamicAttachments) {
        const auto& formats = *desc.dynamicAttachments;
        rendering.colorAttachmentCount = desc.colorAttachmentCount;
        rendering.pColorAttachmentFormats = formats.colorFormats.data();
        rendering.depthAttachmentFormat = formats.depthFormat;
        rendering.stencilAttachmentFormat = formats.stencilFormat;
        pipelineInfo.pNext = &rendering;
    }
    VkPipelineCreationFeedback feedback{};VkPipelineCreationFeedbackCreateInfo cacheFeedback{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};cacheFeedback.pPipelineCreationFeedback=&feedback;
    if (cacheFeedbackEnabled_) {
        cacheFeedback.pNext = const_cast<void*>(pipelineInfo.pNext);
        pipelineInfo.pNext = &cacheFeedback;
    }

    VkPipeline pipeline = VK_NULL_HANDLE;
    std::shared_lock<std::shared_mutex> creationLock(checkpointMutex_, std::defer_lock);
    if (checkpointOwner_) creationLock.lock();
    const auto start = std::chrono::steady_clock::now();
    vkCheck(
        vkCreateGraphicsPipelines(
            device_, pipelineCache_, 1, &pipelineInfo, nullptr, &pipeline),
        "vkCreateGraphicsPipelines");
    notePipelineCache(feedback, Creation::Graphics, start);
    if (checkpointOwner_) {
        creationLock.unlock();
        checkpointAfterMiss(feedback);
    }
    if (pipelineInspection_) {
        const std::lock_guard<std::mutex> lock(pipelineInspectionMutex());
        pipelineInspection_->inspect(pipeline,pipelineInfo.flags);
    }
    try {
        std::shared_lock<std::shared_mutex> guard(localMutex_);
        const auto found = localPasses_.find(desc.renderPass);
        if (found != localPasses_.end()) found->second->prepareVariants(pipeline, pipelineInfo);
    } catch (...) {
        vkDestroyPipeline(device_, pipeline, nullptr);
        throw;
    }
    return pipeline;
}

void VulkanRhi::destroyPipeline(const VkPipeline pipeline) {
    vkDestroyPipeline(device_, pipeline, nullptr);
}

VkDescriptorSetLayout VulkanRhi::createDescriptorSetLayout(
    const std::vector<DescriptorBindingDesc>& bindings) {
    std::vector<VkDescriptorSetLayoutBinding> layoutBindings(bindings.size());
    for (std::size_t index = 0; index < bindings.size(); ++index) {
        layoutBindings[index].binding = bindings[index].binding;
        layoutBindings[index].descriptorType = bindings[index].type;
        layoutBindings[index].descriptorCount = bindings[index].count;
        layoutBindings[index].stageFlags = bindings[index].stages;
    }
    VkDescriptorSetLayoutCreateInfo createInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    createInfo.bindingCount =
        static_cast<std::uint32_t>(layoutBindings.size());
    createInfo.pBindings = layoutBindings.data();
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    vkCheck(
        vkCreateDescriptorSetLayout(device_, &createInfo, nullptr, &layout),
        "vkCreateDescriptorSetLayout");
    return layout;
}

void VulkanRhi::destroyDescriptorSetLayout(const VkDescriptorSetLayout layout) {
    vkDestroyDescriptorSetLayout(device_, layout, nullptr);
}

VkDescriptorPool VulkanRhi::createDescriptorPool(
    const DescriptorPoolDesc& desc) {
    std::vector<VkDescriptorPoolSize> poolSizes(desc.sizes.size());
    for (std::size_t index = 0; index < desc.sizes.size(); ++index) {
        poolSizes[index].type = desc.sizes[index].type;
        poolSizes[index].descriptorCount = desc.sizes[index].count;
    }
    VkDescriptorPoolCreateInfo createInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    createInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
    createInfo.pPoolSizes = poolSizes.data();
    createInfo.maxSets = desc.maxSets;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    vkCheck(
        vkCreateDescriptorPool(device_, &createInfo, nullptr, &pool),
        "vkCreateDescriptorPool");
    return pool;
}

void VulkanRhi::destroyDescriptorPool(const VkDescriptorPool pool) {
    vkDestroyDescriptorPool(device_, pool, nullptr);
}

std::vector<VkDescriptorSet> VulkanRhi::allocateDescriptorSets(
    const VkDescriptorPool pool,
    const VkDescriptorSetLayout layout,
    const std::uint32_t count) {
    const std::vector<VkDescriptorSetLayout> layouts(count, layout);
    VkDescriptorSetAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocateInfo.descriptorPool = pool;
    allocateInfo.descriptorSetCount = count;
    allocateInfo.pSetLayouts = layouts.data();
    std::vector<VkDescriptorSet> sets(count);
    vkCheck(
        vkAllocateDescriptorSets(device_, &allocateInfo, sets.data()),
        "vkAllocateDescriptorSets");
    return sets;
}

void VulkanRhi::writeDescriptorImage(const DescriptorImageWrite& write) {
    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = write.layout;
    imageInfo.imageView = write.view;
    imageInfo.sampler = write.sampler;
    VkWriteDescriptorSet descriptorWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    descriptorWrite.dstSet = write.set;
    descriptorWrite.dstBinding = write.binding;
    descriptorWrite.descriptorCount = 1;
    descriptorWrite.descriptorType = write.type;
    descriptorWrite.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(device_, 1, &descriptorWrite, 0, nullptr);
}

void VulkanRhi::writeDescriptorImageArray(
    const DescriptorImageArrayWrite& write) {
    VkWriteDescriptorSet descriptorWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    descriptorWrite.dstSet = write.set;
    descriptorWrite.dstBinding = write.binding;
    descriptorWrite.descriptorCount =
        static_cast<std::uint32_t>(write.elements.size());
    descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    descriptorWrite.pImageInfo = write.elements.data();
    vkUpdateDescriptorSets(device_, 1, &descriptorWrite, 0, nullptr);
}

void VulkanRhi::writeDescriptorBuffer(const DescriptorBufferWrite& write) {
    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = write.buffer;
    bufferInfo.range = write.range;
    VkWriteDescriptorSet descriptorWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    descriptorWrite.dstSet = write.set;
    descriptorWrite.dstBinding = write.binding;
    descriptorWrite.descriptorCount = 1;
    descriptorWrite.descriptorType = write.type;
    descriptorWrite.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(device_, 1, &descriptorWrite, 0, nullptr);
}

VkRenderPass VulkanRhi::createRenderPass(const RenderPassDesc& desc) {
    validateRenderPassDesc(desc);
    for(const auto& source:desc.attachments)if(source.samples!=VK_SAMPLE_COUNT_1_BIT
        &&(imageSampleCounts(source.format,source.isDepth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)&source.samples)==0)
        throw std::runtime_error("Requested attachment sampling is unavailable");
    std::vector<VkAttachmentDescription> attachments(desc.attachments.size());
    std::vector<VkAttachmentReference> colorReferences;
    VkAttachmentReference depthReference{};
    for (std::size_t index = 0; index < desc.attachments.size(); ++index) {
        const RenderPassAttachmentDesc& source = desc.attachments[index];
        VkAttachmentDescription& attachment = attachments[index];
        attachment.format = source.format;
        attachment.samples = source.samples;
        attachment.loadOp = source.clear
            ? VK_ATTACHMENT_LOAD_OP_CLEAR
            : source.load?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = source.store
            ? VK_ATTACHMENT_STORE_OP_STORE
            : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.stencilLoadOp = source.clearStencil ? VK_ATTACHMENT_LOAD_OP_CLEAR
            : source.isDepth && source.load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.stencilStoreOp = source.isDepth&&source.load&&source.store?VK_ATTACHMENT_STORE_OP_STORE:VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout = source.initialLayout;
        attachment.finalLayout = source.finalLayout;
        if (source.isDepth&&static_cast<std::int32_t>(index)==desc.depthAttachment) {
            depthReference.attachment = static_cast<std::uint32_t>(index);
            depthReference.layout =
                desc.depthReadOnly?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        } else if(!source.isDepth) {
            VkAttachmentReference reference{};
            reference.attachment = static_cast<std::uint32_t>(index);
            reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorReferences.push_back(reference);
        }
    }

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount =
        static_cast<std::uint32_t>(colorReferences.size());
    subpass.pColorAttachments =
        colorReferences.empty() ? nullptr : colorReferences.data();
    subpass.pDepthStencilAttachment =
        desc.depthAttachment >= 0 ? &depthReference : nullptr;

    std::vector<VkSubpassDependency> dependencies;
    if(!desc.dependencies.empty())dependencies=desc.dependencies;
    else if (desc.externalReadDependency) {
        VkSubpassDependency externalToPass{};
        externalToPass.srcSubpass = VK_SUBPASS_EXTERNAL;
        externalToPass.dstSubpass = 0;
        externalToPass.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        externalToPass.dstStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        externalToPass.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        externalToPass.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        if(desc.depthAttachment>=0){
            externalToPass.dstStageMask |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            // STORE preserves the values but is still an attachment memory write.
            externalToPass.dstAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }
        externalToPass.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
        dependencies.push_back(externalToPass);

        VkSubpassDependency passToExternal{};
        passToExternal.srcSubpass = 0;
        passToExternal.dstSubpass = VK_SUBPASS_EXTERNAL;
        passToExternal.srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        passToExternal.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        passToExternal.srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        if(desc.depthAttachment>=0){
            passToExternal.srcStageMask |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            passToExternal.srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            if(desc.depthReadOnly)passToExternal.srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        }
        passToExternal.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        passToExternal.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
        dependencies.push_back(passToExternal);
    }

    VkRenderPassCreateInfo renderPassInfo{
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    renderPassInfo.attachmentCount =
        static_cast<std::uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount =
        static_cast<std::uint32_t>(dependencies.size());
    renderPassInfo.pDependencies =
        dependencies.empty() ? nullptr : dependencies.data();
    VkRenderPass renderPass = VK_NULL_HANDLE;
    vkCheck(
        vkCreateRenderPass(device_, &renderPassInfo, nullptr, &renderPass),
        "vkCreateRenderPass");
    try{if(!desc.attachments.empty()){std::lock_guard<std::mutex> lock(renderPassMutex_);
        renderPassSamples_[renderPass]=desc.attachments.empty()?VK_SAMPLE_COUNT_1_BIT:desc.attachments.front().samples;}
    }
    catch(...){vkDestroyRenderPass(device_,renderPass,nullptr);throw;}
    return renderPass;
}

void VulkanRhi::destroyRenderPass(const VkRenderPass renderPass) {
    {std::lock_guard<std::mutex> lock(renderPassMutex_);renderPassSamples_.erase(renderPass);}
    vkDestroyRenderPass(device_, renderPass, nullptr);
}

VkFramebuffer VulkanRhi::createFramebuffer(const FramebufferDesc& desc) {
    VkFramebufferCreateInfo framebufferInfo{
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebufferInfo.renderPass = desc.renderPass;
    framebufferInfo.attachmentCount =
        static_cast<std::uint32_t>(desc.attachments.size());
    framebufferInfo.pAttachments = desc.attachments.data();
    framebufferInfo.width = desc.width;
    framebufferInfo.height = desc.height;
    framebufferInfo.layers = 1;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    vkCheck(
        vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &framebuffer),
        "vkCreateFramebuffer");
    return framebuffer;
}

void VulkanRhi::destroyFramebuffer(const VkFramebuffer framebuffer) {
    vkDestroyFramebuffer(device_, framebuffer, nullptr);
}

// ---------------------------------------------------------------------------
// VulkanCommandRecorder
// ---------------------------------------------------------------------------

void VulkanCommandRecorder::beginRenderPass(const RenderPassBeginDesc& desc) {
    VkRenderPassBeginInfo beginInfo{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    beginInfo.renderPass = desc.renderPass;
    beginInfo.framebuffer = desc.framebuffer;
    beginInfo.renderArea.extent = desc.extent;
    beginInfo.clearValueCount =
        static_cast<std::uint32_t>(desc.clearValues.size());
    beginInfo.pClearValues = desc.clearValues.data();
    vkCmdBeginRenderPass(
        commandBuffer_, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
}

void VulkanCommandRecorder::beginDynamicRendering(const VkRenderingInfo& info) {
    if (!supportsDynamicRendering()) throw std::logic_error("Dynamic rendering requires an enabled device feature");
    dynamicRendering_.begin(commandBuffer_, &info);
}

void VulkanCommandRecorder::endDynamicRendering() {
    if (!supportsDynamicRendering()) throw std::logic_error("Dynamic rendering requires an enabled device feature");
    dynamicRendering_.end(commandBuffer_);
}

void VulkanCommandRecorder::endRenderPass() {
    vkCmdEndRenderPass(commandBuffer_);
}

void VulkanCommandRecorder::setViewport(
    const float width,
    const float height,
    const float x,
    const float y) {
    VkViewport viewport{};
    viewport.x = x;
    viewport.y = y;
    viewport.width = width;
    viewport.height = height;
    viewport.maxDepth = 1.0F;
    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
}

void VulkanCommandRecorder::setScissor(
    const VkExtent2D extent,
    const VkOffset2D offset) {
    const VkRect2D scissor{offset, extent};
    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
}

void VulkanCommandRecorder::bindPipeline(const VkPipeline pipeline) {
    if (exclusiveRecording_ && boundGraphicsPipeline_ == pipeline) return;
    vkCmdBindPipeline(
        commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
        localPipelines_ ? localPipelines_->at(pipeline) : pipeline);
    boundGraphicsPipeline_ = pipeline;
}

void VulkanCommandRecorder::bindDescriptorSet(
    const VkPipelineLayout layout,
    const VkDescriptorSet set) {
    bindGraphicsDescriptorSets(layout, &set, 1);
}

void VulkanCommandRecorder::bindGraphicsDescriptorSets(VkPipelineLayout layout, const VkDescriptorSet* sets,
                                                         std::uint32_t count) {
    if (!layout || !count || !sets || std::any_of(sets, sets + count, [](auto set) { return !set; }))
        throw std::invalid_argument("Incomplete graphics descriptor table");
    if (exclusiveRecording_ && !graphicsSets_.changed(layout, sets, count)) return;
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, count, sets, 0, nullptr);
}

void VulkanCommandRecorder::pushConstants(
    const VkPipelineLayout layout,
    const VkShaderStageFlags stages,
    const std::uint32_t offset,
    const void* data,
    const std::uint32_t size) {
    vkCmdPushConstants(commandBuffer_, layout, stages, offset, size, data);
}

void VulkanCommandRecorder::bindVertexBuffer(
    const VkBuffer buffer,
    const VkDeviceSize offset) {
    const VkDeviceSize offsets[] = {offset};
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &buffer, offsets);
}

void VulkanCommandRecorder::bindIndexBuffer(
    const VkBuffer buffer,
    const VkDeviceSize offset) {
    vkCmdBindIndexBuffer(
        commandBuffer_, buffer, offset, VK_INDEX_TYPE_UINT32);
}

void VulkanCommandRecorder::bindVertexStream(std::uint32_t binding,VkBuffer buffer,VkDeviceSize offset) {
    if(binding>=kMaximumVertexBindings||!buffer)throw std::invalid_argument("Invalid vertex stream binding or buffer");
    vkCmdBindVertexBuffers(commandBuffer_,binding,1,&buffer,&offset);
}

void VulkanCommandRecorder::draw(const std::uint32_t vertexCount) {
    vkCmdDraw(commandBuffer_, vertexCount, 1, 0, 0);
}

void VulkanCommandRecorder::drawIndexed(
    const std::uint32_t indexCount,
    const std::uint32_t firstIndex,
    const std::uint32_t instanceCount,
    const std::uint32_t firstInstance) {
    vkCmdDrawIndexed(
        commandBuffer_, indexCount, instanceCount, firstIndex, 0,
        firstInstance);
}

namespace {
VkImageMemoryBarrier makeImageBarrier(const ImageBarrierDesc& barrier,
    VkPipelineStageFlags& sourceStage, VkPipelineStageFlags& destinationStage) {
    validateImageBarrier(barrier);
    VkImageMemoryBarrier imageBarrier{
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    imageBarrier.oldLayout = barrier.oldLayout;
    imageBarrier.newLayout = barrier.newLayout;
    imageBarrier.srcQueueFamilyIndex = barrier.ownership.source;
    imageBarrier.dstQueueFamilyIndex = barrier.ownership.destination;
    imageBarrier.image = barrier.image;
    imageBarrier.subresourceRange.aspectMask = barrier.aspectMask;
    imageBarrier.subresourceRange.baseMipLevel = barrier.baseMipLevel;
    imageBarrier.subresourceRange.levelCount = barrier.mipLevels;
    imageBarrier.subresourceRange.layerCount = barrier.layerCount;
    imageBarrier.subresourceRange.baseArrayLayer = barrier.baseArrayLayer;

    sourceStage = barrier.srcStageMask;
    destinationStage = barrier.dstStageMask;
    imageBarrier.srcAccessMask = barrier.srcAccessMask;
    imageBarrier.dstAccessMask = barrier.dstAccessMask;
    if (sourceStage == 0 && destinationStage == 0) {
        sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        destinationStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        if (barrier.newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            imageBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (
            barrier.newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            imageBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        }
        if (barrier.oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            imageBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (
            barrier.oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            imageBarrier.srcAccessMask =
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            sourceStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        }
    }
    return imageBarrier;
}
}

void VulkanCommandRecorder::imageBarrier(const ImageBarrierDesc& barrier) {
    VkPipelineStageFlags sourceStage{}, destinationStage{};
    const auto imageBarrier = makeImageBarrier(barrier, sourceStage, destinationStage);
    vkCmdPipelineBarrier(
        commandBuffer_,
        sourceStage,
        destinationStage,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &imageBarrier);
}

void VulkanCommandRecorder::imageBarriers(const ImageBarrierDesc* barriers, std::size_t count) {
    if (!count) return;
    if (!barriers) throw std::invalid_argument("Missing image barrier storage");
    if (count > UINT32_MAX) throw std::length_error("Too many image barriers");
    if (count == 1) {
        imageBarrier(*barriers);
        return;
    }
    // Successive transitions of the same image must preserve their order.
    for (std::size_t i = 1; i < count; ++i) {
        const auto* found = std::find_if(barriers, barriers + i,
            [&](const ImageBarrierDesc& prior) { return prior.image == barriers[i].image; });
        if (found != barriers + i) {
            ICommandRecorder::imageBarriers(barriers, count);
            return;
        }
    }
    VkPipelineStageFlags sources = 0;
    VkPipelineStageFlags destinations = 0;
    std::vector<VkImageMemoryBarrier> images;
    images.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        VkPipelineStageFlags source{}, destination{};
        images.push_back(makeImageBarrier(barriers[i], source, destination));
        sources |= source;
        destinations |= destination;
    }
    vkCmdPipelineBarrier(commandBuffer_, sources, destinations, 0, 0, nullptr,
         0, nullptr, static_cast<std::uint32_t>(images.size()), images.data());
}

void VulkanCommandRecorder::drawIndexedIndirect(
    VkBuffer buffer, VkDeviceSize offset, std::uint32_t drawCount,
    std::uint32_t stride) {
    if (drawCount == 0) return;
    if (buffer == VK_NULL_HANDLE || offset % 4 != 0
        || stride < sizeof(VkDrawIndexedIndirectCommand) || stride % 4 != 0)
        throw std::invalid_argument("Invalid indexed indirect draw parameters");
    vkCmdDrawIndexedIndirect(commandBuffer_, buffer, offset, drawCount, stride);
}

void VulkanCommandRecorder::dispatch(
    const std::uint32_t groupCountX,
    const std::uint32_t groupCountY,
    const std::uint32_t groupCountZ) {
    if (!groupCountX || !groupCountY || !groupCountZ) throw std::invalid_argument("Empty compute dispatch");
    vkCmdDispatch(commandBuffer_, groupCountX, groupCountY, groupCountZ);
}

void VulkanCommandRecorder::bufferBarrier(const BufferBarrierDesc& barrier) {
    barrier.ownership.validate();
    VkBufferMemoryBarrier bufferBarrier{
        VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    bufferBarrier.srcAccessMask = barrier.srcAccessMask;
    bufferBarrier.dstAccessMask = barrier.dstAccessMask;
    bufferBarrier.srcQueueFamilyIndex = barrier.ownership.source;
    bufferBarrier.dstQueueFamilyIndex = barrier.ownership.destination;
    bufferBarrier.buffer = barrier.buffer;
    bufferBarrier.offset = barrier.offset;
    bufferBarrier.size = barrier.size;
    const VkPipelineStageFlags sourceStage = barrier.srcStageMask == 0
        ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
        : barrier.srcStageMask;
    const VkPipelineStageFlags destinationStage = barrier.dstStageMask == 0
        ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT
        : barrier.dstStageMask;
    vkCmdPipelineBarrier(
        commandBuffer_, sourceStage, destinationStage, 0, 0, nullptr, 1,
        &bufferBarrier, 0, nullptr);
}

void VulkanCommandRecorder::bufferBarriers(const BufferBarrierDesc* barriers,std::size_t count){
    if(count&&!barriers)throw std::invalid_argument("Missing buffer barrier storage");
    if(count>UINT32_MAX)throw std::length_error("Too many buffer barriers");
    if(!count)return;
    struct Batch{VkPipelineStageFlags source,destination;std::vector<VkBufferMemoryBarrier> buffers;};
    std::vector<Batch> batches;std::unordered_set<VkBuffer> pending;pending.reserve(count);
    const auto flush=[&]{for(const auto& batch:batches)
        vkCmdPipelineBarrier(commandBuffer_,batch.source,batch.destination,0,0,nullptr,
            static_cast<std::uint32_t>(batch.buffers.size()),batch.buffers.data(),0,nullptr);
        batches.clear();pending.clear();};
    for(std::size_t i=0;i<count;++i){const auto& barrier=barriers[i];
        // Independent buffers may share a non-adjacent stage group. A repeated
        // handle retires every group before the next possible alias access.
        if(pending.find(barrier.buffer)!=pending.end())flush();
        pending.insert(barrier.buffer);
        const VkPipelineStageFlags source=barrier.srcStageMask?barrier.srcStageMask:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        const VkPipelineStageFlags destination=barrier.dstStageMask?barrier.dstStageMask:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        auto batch=std::find_if(batches.begin(),batches.end(),[&](const auto& value){return value.source==source&&value.destination==destination;});
        if(batch==batches.end()){batches.push_back({source,destination,{}});batch=std::prev(batches.end());}
        VkBufferMemoryBarrier entry{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};entry.srcAccessMask=barrier.srcAccessMask;entry.dstAccessMask=barrier.dstAccessMask;
        barrier.ownership.validate();
        entry.srcQueueFamilyIndex=barrier.ownership.source;entry.dstQueueFamilyIndex=barrier.ownership.destination;
        entry.buffer=barrier.buffer;entry.offset=barrier.offset;entry.size=barrier.size;batch->buffers.push_back(entry);
    }
    flush();
}

void VulkanCommandRecorder::clearColorImage(
    const VkImage image,
    const VkImageLayout layout,
    const VkClearColorValue& color) {
    VkImageSubresourceRange range{};
    range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    range.levelCount = 1;
    range.layerCount = 1;
    vkCmdClearColorImage(commandBuffer_, image, layout, &color, 1, &range);
}

void VulkanCommandRecorder::copyColorImage(VkImage source, VkImage destination, VkExtent2D extent) {
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {extent.width, extent.height, 1};
    vkCmdCopyImage(commandBuffer_, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

void VulkanCommandRecorder::copyImageToBuffer(
    const VkImage image,
    const VkBuffer buffer,
    const VkExtent2D extent) {
    VkBufferImageCopy copy{};
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(
        commandBuffer_,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        buffer,
        1,
        &copy);
}

void VulkanCommandRecorder::writeTimestamp(
    const VkQueryPool pool,
    const std::uint32_t query,
    const VkPipelineStageFlagBits stage) {
    vkCmdWriteTimestamp(commandBuffer_, stage, pool, query);
}

}  // namespace azurerender::rhi
