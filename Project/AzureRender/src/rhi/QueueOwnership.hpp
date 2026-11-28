#pragma once

#include "rhi/Rhi.hpp"

namespace azurerender::rhi {

inline std::uint32_t dedicatedComputeFamily(
    const std::vector<VkQueueFamilyProperties>& families, std::uint32_t graphicsFamily) noexcept {
    for (std::uint32_t index = 0; index < families.size(); ++index) {
        const auto& family = families[index];
        if (index != graphicsFamily && family.queueCount && family.timestampValidBits &&
            (family.queueFlags & VK_QUEUE_COMPUTE_BIT) && !(family.queueFlags & VK_QUEUE_GRAPHICS_BIT))
            return index;
    }
    return VK_QUEUE_FAMILY_IGNORED;
}

// Submit the release on the producer queue, signal a semaphore, then wait
// before the acquire on the consumer queue. Both halves describe the same range.
template<class Barrier>
struct QueueOwnershipBarriers {
    Barrier release;
    Barrier acquire;
};

template<class Barrier>
QueueOwnershipBarriers<Barrier> splitQueueOwnership(Barrier use, QueueFamilyTransfer families) {
    families.validate();
    if (families.source == VK_QUEUE_FAMILY_IGNORED || families.source == families.destination)
        throw std::invalid_argument("Ownership transfer requires distinct queue families");
    if (!use.srcStageMask || !use.dstStageMask)
        throw std::invalid_argument("Ownership transfer requires explicit pipeline stages");
    use.ownership = families;
    QueueOwnershipBarriers<Barrier> halves{use, use};
    halves.release.dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    halves.release.dstAccessMask = 0;
    halves.acquire.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    halves.acquire.srcAccessMask = 0;
    return halves;
}

} // namespace azurerender::rhi
