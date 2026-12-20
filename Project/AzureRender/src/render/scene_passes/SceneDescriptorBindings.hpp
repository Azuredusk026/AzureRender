#pragma once

#include "rhi/Rhi.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace azurerender {
struct SceneDescriptorLayout {
    std::size_t slots = 0;
    std::size_t materials = 0;
    bool bindless = false;
    bool probeField = false;
    bool fog = false;
    bool clipmap = false;
    bool objectShadows = false;
    bool outlineProjection = false;
    bool opaqueRadiance = false;
    bool surfaceRadiance = false;
    bool diagnostics = false;
    bool frameSelection = false;
    bool shadowHistory = false;
    std::uint32_t indexedReserve = 0;

    struct Plan {
        std::vector<rhi::DescriptorBindingDesc> bindings;
        rhi::DescriptorPoolDesc pool;
        std::uint32_t setsPerSlot;
    };
    Plan plan() const;
};

class SceneDescriptorBindings final {
public:
    using Sets = std::vector<VkDescriptorSet>;
    using Write = std::function<void(const Sets&)>;
    struct Range {
        std::uint32_t first;
        std::uint32_t count;
    };

    SceneDescriptorBindings() = default;
    ~SceneDescriptorBindings() { reset(); }
    SceneDescriptorBindings(const SceneDescriptorBindings&) = delete;
    SceneDescriptorBindings& operator=(const SceneDescriptorBindings&) = delete;

    // The backend outlives the layout. Writers borrow pending sets synchronously.
    void initialize(rhi::IRhi&, const SceneDescriptorLayout&, const Write&);
    void rebuild(const Write&);
    void reset() noexcept;

    VkDescriptorSetLayout layout() const noexcept { return layout_; }
    const Sets& sets() const noexcept { return sets_; }
    Range range(std::size_t slot) const;
    VkDescriptorSet at(std::size_t slot, std::size_t material) const;

private:
    void releasePool() noexcept;

    rhi::IRhi* backend_ = nullptr;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    rhi::DescriptorPoolDesc capacity_;
    std::uint32_t setsPerSlot_ = 0;
    std::size_t materials_ = 0;
    Sets sets_;
};
} // namespace azurerender
