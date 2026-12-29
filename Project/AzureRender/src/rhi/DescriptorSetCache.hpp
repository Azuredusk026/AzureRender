#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cstdint>

namespace azurerender::rhi {

// Recording may skip a bind only when every set and the layout match.
// Larger tables are valid. They bypass this small cache and invalidate it.
class DescriptorSetCache final {
public:
    bool changed(VkPipelineLayout layout, const VkDescriptorSet* sets, std::uint32_t count) noexcept {
        if (count > sets_.size() || !count || !sets) {
            clear();
            return true;
        }
        if (layout_ == layout && count_ == count && std::equal(sets, sets + count, sets_.begin())) return false;
        layout_ = layout;
        count_ = count;
        std::copy_n(sets, count, sets_.begin());
        return true;
    }
    void clear() noexcept { count_ = 0; }

private:
    VkPipelineLayout layout_{};
    std::uint32_t count_{};
    std::array<VkDescriptorSet, 4> sets_{};
};
} // namespace azurerender::rhi
