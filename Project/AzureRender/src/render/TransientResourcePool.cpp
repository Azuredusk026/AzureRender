#include "render/TransientResourcePool.hpp"
#include <algorithm>
#include <stdexcept>
namespace azurerender {
TransientResourceLease TransientResourcePool::acquireImage(
    const TransientResourceKey& key, std::uint64_t frame) {
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.extent = {key.width, key.height, 1};
    image.mipLevels = 1;
    image.arrayLayers = 1;
    image.format = key.format;
    image.usage = key.usage;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    return acquireImage(image, false, frame);
}

void TransientResourcePool::validateImage(const VkImageCreateInfo& image) {
    if (image.sType != VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO || image.pNext
        || image.sharingMode != VK_SHARING_MODE_EXCLUSIVE || image.queueFamilyIndexCount
        || image.pQueueFamilyIndices || image.initialLayout != VK_IMAGE_LAYOUT_UNDEFINED
        || !image.extent.width || !image.extent.height || !image.extent.depth
        || !image.mipLevels || !image.arrayLayers || !image.samples || !image.usage
        || image.format == VK_FORMAT_UNDEFINED
        || (image.imageType != VK_IMAGE_TYPE_3D && image.extent.depth != 1)
        || (image.imageType == VK_IMAGE_TYPE_3D && image.arrayLayers != 1)
        || (image.imageType == VK_IMAGE_TYPE_1D && image.extent.height != 1)
        || (image.imageType != VK_IMAGE_TYPE_1D && image.imageType != VK_IMAGE_TYPE_2D
            && image.imageType != VK_IMAGE_TYPE_3D))
        throw std::invalid_argument("Invalid transient image description");
}

TransientResourceLease TransientResourcePool::acquireImage(
    const VkImageCreateInfo& image, bool hostVisible, std::uint64_t frame) {
    validateImage(image);
    for (auto& entry : images_) {
        const auto& old = entry.description;
        if (entry.inUse || entry.hostVisible != hostVisible || old.imageType != image.imageType
            || old.flags != image.flags || old.format != image.format || old.tiling != image.tiling
            || old.usage != image.usage || old.samples != image.samples || old.mipLevels != image.mipLevels
            || old.arrayLayers != image.arrayLayers || old.extent.width != image.extent.width
            || old.extent.height != image.extent.height || old.extent.depth != image.extent.depth)
            continue;
        entry.inUse = true; entry.lease.frame = frame; return entry.lease;
    }
    TransientResourceLease lease{};
    lease.frame = frame;
    lease.image = allocator_.createImage(image, hostVisible);
    try { images_.push_back({image, hostVisible, lease, true}); }
    catch (...) { allocator_.destroyImage(lease.image); throw; }
    return lease;
}

void TransientResourcePool::cancelUnsubmitted(const TransientResourceLease& lease) noexcept {
    if (lease.image.image != VK_NULL_HANDLE)
        for (auto& entry : images_)
            if (entry.lease.image.image == lease.image.image && entry.lease.frame == lease.frame) {
                entry.inUse = false;
                return;
            }
    if (lease.buffer.buffer != VK_NULL_HANDLE)
        for (auto& entry : buffers_)
            if (entry.lease.buffer.buffer == lease.buffer.buffer && entry.lease.frame == lease.frame) {
                entry.inUse = false;
                return;
            }
}
TransientResourceLease TransientResourcePool::acquireBuffer(
    VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, std::uint64_t frame) {
    if (!size || !usage) throw std::invalid_argument("Invalid transient buffer description");
    for (auto& entry : buffers_)
        if (!entry.inUse && entry.size == size && entry.usage == usage && entry.hostVisible == hostVisible) {
            entry.inUse = true; entry.lease.frame = frame; return entry.lease;
        }
    TransientResourceLease lease{};
    lease.frame = frame;
    lease.buffer = allocator_.createBuffer(size, usage, hostVisible);
    try { buffers_.push_back({size, usage, hostVisible, lease, true}); }
    catch (...) { allocator_.destroyBuffer(lease.buffer); throw; }
    return lease;
}
void TransientResourcePool::retireFrame(std::uint64_t completedFrame) {
    for (auto& entry : images_) if (entry.lease.frame <= completedFrame) entry.inUse = false;
    for (auto& entry : buffers_) if (entry.lease.frame <= completedFrame) entry.inUse = false;
}
void TransientResourcePool::abandonFrame(std::uint64_t unsubmittedFrame) noexcept {
    for (auto& entry : images_) if (entry.lease.frame == unsubmittedFrame) entry.inUse = false;
    for (auto& entry : buffers_) if (entry.lease.frame == unsubmittedFrame) entry.inUse = false;
}
void TransientResourcePool::trim() {
    images_.erase(std::remove_if(images_.begin(), images_.end(), [&](auto& entry) {
        if (entry.inUse) return false;
        allocator_.destroyImage(entry.lease.image); return true;
    }), images_.end());
    buffers_.erase(std::remove_if(buffers_.begin(), buffers_.end(), [&](auto& entry) {
        if (entry.inUse) return false;
        allocator_.destroyBuffer(entry.lease.buffer); return true;
    }), buffers_.end());
}
void TransientResourcePool::clear() noexcept {
    for (auto& entry : images_) allocator_.destroyImage(entry.lease.image);
    for (auto& entry : buffers_) allocator_.destroyBuffer(entry.lease.buffer);
    images_.clear(); buffers_.clear();
}
} // namespace azurerender
