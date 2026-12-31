#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanResult.hpp"
#include "rhi/VulkanMipmaps.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace azurerender::rhi {
namespace {

bool validPayload(const GpuImage& image, std::size_t bytes) {
    std::size_t size = 0;
    auto w = image.width, h = image.height;
    for (std::uint32_t level = 0; level < image.mipLevels; ++level) {
        if (w > (std::numeric_limits<std::size_t>::max() - size) / h / 4) return false;
        size += std::size_t(w) * h * 4;
        if (level == 0 && size == bytes) return true; // generate the remaining mips
        if (w == 1 && h == 1 && level + 1 != image.mipLevels) return false;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return size == bytes;
}

void transition(VkCommandBuffer command, const GpuImage& image, bool begin) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, image.mipLevels, 0, 1};
    barrier.oldLayout = begin ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = begin ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = begin ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = begin ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command, begin ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,
                         begin ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);
}

// One region for consecutive whole rows, plus any partial row on either side.
// All offsets are in texels until the final bufferOffset conversion.
std::vector<VkBufferImageCopy> regions(const GpuImage& image, std::size_t texel,
                                      std::size_t count, std::size_t stagingOffset) {
    std::vector<VkBufferImageCopy> result;
    unsigned w = image.width, h = image.height;
    for (unsigned level = 0; level < image.mipLevels && count; ++level) {
        const auto size = std::size_t(w) * h;
        if (texel >= size) {
            texel -= size;
        } else {
            while (count && texel < size) {
                const auto x = static_cast<unsigned>(texel % w), y = static_cast<unsigned>(texel / w);
                const auto width = static_cast<unsigned>(std::min<std::size_t>(count, w - x));
                const auto rows = width == w ? std::min<std::size_t>(count / w, h - y) : 1;
                VkBufferImageCopy part{};
                part.bufferOffset = stagingOffset;
                part.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                part.imageOffset = {static_cast<int>(x), static_cast<int>(y), 0};
                part.imageExtent = {width, static_cast<unsigned>(rows), 1};
                result.push_back(part);
                count -= rows * width;
                texel += rows * width;
                stagingOffset += rows * width * 4;
            }
            texel = 0;
        }
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    if (count) throw std::invalid_argument("Texture slice exceeds its mip chain");
    return result;
}

class Batch final : public ITextureUploadBatch {
public:
    Batch(VkDevice device, VkQueue queue, VkCommandPool pool, IGpuAllocator& allocator, std::size_t capacity)
        : device_(device), queue_(queue), pool_(pool), allocator_(allocator), capacity_(capacity) {
        if (capacity < 4 || capacity > 512u * 1024 * 1024) throw std::invalid_argument("Invalid upload capacity");
        VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        vkCheck(vkCreateFence(device_, &info, nullptr, &fence_), "texture upload fence");
    }
    ~Batch() override {
        if (pending_) {
            const auto result = vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
            if (result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST) std::terminate();
        }
        if (command_) vkFreeCommandBuffers(device_, pool_, 1, &command_);
        allocator_.destroyBuffer(staging_);
        vkDestroyFence(device_, fence_, nullptr);
    }

    bool ready() override {
        if (!pending_) return true;
        const auto result = vkGetFenceStatus(device_, fence_);
        if (result == VK_NOT_READY) return false;
        vkCheck(result, "poll texture upload");
        pending_ = false;
        vkFreeCommandBuffers(device_, pool_, 1, &command_);
        command_ = VK_NULL_HANDLE;
        used_ = 0;
        return true;
    }

    void append(const GpuImage& image, const std::uint8_t* data, std::size_t offset,
                std::size_t bytes, std::size_t total) override {
        if (pending_ || !image.image || !image.width || !image.height || !image.mipLevels ||
            image.depth != 1 || image.arrayLayers != 1 || !data || !bytes || (offset | bytes | total) % 4 ||
            offset > total || bytes > total - offset || bytes > capacity_ - used_ ||
            offset != nextOffset_ || (offset && (image.image != continuing_ || total != expectedBytes_)) ||
            (!offset && !validPayload(image, total)))
            throw std::invalid_argument("Invalid RGBA texture upload slice");
        const auto copies = regions(image, offset / 4, bytes / 4, used_);
        if (!command_) begin();
        std::memcpy(static_cast<std::uint8_t*>(staging_.mapped) + used_, data, bytes);
        if (!offset) transition(command_, image, true);
        vkCmdCopyBufferToImage(command_, staging_.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<std::uint32_t>(copies.size()), copies.data());
        used_ += bytes;
        continuing_ = image.image;
        nextOffset_ = offset + bytes;
        expectedBytes_ = total;
        if (offset + bytes == total) {
            nextOffset_ = 0;
            if (image.mipLevels > 1 && total == std::size_t(image.width) * image.height * 4)
                recordMipmaps(command_, image, image.width, image.height, image.mipLevels);
            else transition(command_, image, false);
        }
    }

    void submit() override {
        if (pending_ || !used_) throw std::logic_error("Texture upload is not recording");
        allocator_.flush(staging_, 0, used_);
        vkCheck(vkEndCommandBuffer(command_), "end texture upload");
        vkCheck(vkResetFences(device_, 1, &fence_), "reset texture upload fence");
        VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submission.commandBufferCount = 1;
        submission.pCommandBuffers = &command_;
        vkCheck(vkQueueSubmit(queue_, 1, &submission, fence_), "submit texture upload");
        pending_ = true;
    }

private:
    void begin() {
        if (!staging_.buffer) staging_ = allocator_.createBuffer(capacity_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        if (!staging_.mapped) throw std::runtime_error("Texture staging buffer requires a mapping");
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = pool_;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        vkCheck(vkAllocateCommandBuffers(device_, &allocation, &command_), "allocate texture upload");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkCheck(vkBeginCommandBuffer(command_, &begin), "begin texture upload");
    }
    VkDevice device_;
    VkQueue queue_;
    VkCommandPool pool_;
    IGpuAllocator& allocator_;
    const std::size_t capacity_;
    GpuBuffer staging_{};
    VkCommandBuffer command_{};
    VkFence fence_{};
    VkImage continuing_{};
    std::size_t nextOffset_ = 0, expectedBytes_ = 0;
    std::size_t used_ = 0;
    bool pending_ = false;
};
} // namespace

std::unique_ptr<ITextureUploadBatch> VulkanRhi::textureUploadBatch(std::size_t frameBytes) {
    return std::make_unique<Batch>(device_, graphicsQueue_, commandPool_, *allocator_, frameBytes);
}
} // namespace azurerender::rhi
