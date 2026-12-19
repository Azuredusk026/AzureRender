#pragma once

#include "rhi/Rhi.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace azurerender {

// One row per physical instance, one slot per primitive. Unavailable
// primitives retain UINT32_MAX after the occlusion pass compacts its commands.
struct IndirectCommandMap {
    std::vector<std::size_t> offsets;
    std::vector<std::uint32_t> slots;

    [[nodiscard]] std::uint32_t slot(std::size_t instance, std::size_t primitive) const {
        const auto begin = offsets.at(instance);
        const auto end = instance + 1 < offsets.size() ? offsets[instance + 1] : slots.size();
        if (begin >= end || primitive >= end - begin) throw std::out_of_range("Indirect primitive index");
        return slots.at(begin + primitive);
    }

    [[nodiscard]] bool complete(std::size_t first, std::uint32_t count, std::size_t primitive) const {
        for (std::uint32_t i = 0; i < count; ++i)
            if (slot(first + i, primitive) == UINT32_MAX) return false;
        return true;
    }
};

// Preserve draw order. Vulkan accepts a 64-bit buffer offset but only a
// 32-bit positive byte stride. A limit of one also covers devices without MDI.
template <class SlotAt>
[[nodiscard]] std::uint32_t recordIndexedIndirect(rhi::ICommandRecorder& commands, VkBuffer buffer,
                                                  VkDeviceSize base, std::uint32_t instances, std::uint32_t limit,
                                                  SlotAt slotAt) {
    if (!limit) throw std::invalid_argument("Indirect draw limit is zero");
    constexpr std::uint32_t bytes = sizeof(VkDrawIndexedIndirectCommand);
    std::uint32_t calls = 0;
    for (std::uint32_t i = 0; i < instances;) {
        const VkDeviceSize first = slotAt(i);
        const auto available = std::min(limit, instances - i);
        std::uint32_t count = 1, stride = bytes;
        if (available > 1) {
            const VkDeviceSize next = slotAt(i + 1);
            if (next > first && next - first <= UINT32_MAX / bytes) {
                const auto step = next - first;
                stride = static_cast<std::uint32_t>(step * bytes);
                count = 2;
                while (count < available && slotAt(i + count) == first + count * step)
                    ++count;
            }
        }
        commands.drawIndexedIndirect(buffer, base + first * bytes, count, stride);
        i += count;
        ++calls;
    }
    return calls;
}
} // namespace azurerender
