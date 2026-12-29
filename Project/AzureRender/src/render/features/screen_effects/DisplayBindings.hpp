#pragma once

#include "render/ColorGradingLutGpu.hpp"
#include "render/features/screen_effects/DisplayGeometry.hpp"

#include <memory>
#include <vector>

namespace azurerender {

struct ColorGradingLutSettings;
struct SceneTarget;
class BloomPyramid;
class TemporalReconstruction;

struct DisplayImages {
    const SceneTarget& target;
    VkSampler sampler;
    VkImageView shadowView;
    VkSampler shadowSampler;
    const TemporalReconstruction* temporal;
    const BloomPyramid* bloom;
    std::uint32_t index;
    // The plain descriptor samples this image when a linear pass is
    // active. The pyramid descriptor keeps its unmodified HDR input.
    VkImageView sceneGraded = VK_NULL_HANDLE;
};

// Descriptor ownership follows frame fences, not swapchain acquisition order.
// Each slot keeps its selected LUT alive through the last accepted submission.
class DisplayBindings final {
public:
    DisplayBindings(rhi::IRhi&, VkDescriptorSetLayout, std::uint32_t frames);
    ~DisplayBindings();
    DisplayBindings(const DisplayBindings&) = delete;
    DisplayBindings& operator=(const DisplayBindings&) = delete;

    static VkDescriptorSetLayout createLayout(rhi::IRhi&);
    void prepare(std::uint32_t frame, const DisplayImages&, const GroundGridUniform&, const ColorGradingLutSettings&);
    VkDescriptorSet descriptor(std::uint32_t frame, bool bloom) const;
    bool ready() const noexcept { return current_ != nullptr; }
    const ColorGradingLutGpu& lut() const;

private:
    struct Slot {
        rhi::GpuBuffer grid{};
        std::shared_ptr<ColorGradingLutGpu> lut;
    };
    void selectLut(const ColorGradingLutSettings&);
    void release() noexcept;
    rhi::IRhi& rhi_;
    VkDescriptorPool pool_{};
    std::vector<VkDescriptorSet> sets_;
    std::vector<Slot> slots_;
    std::shared_ptr<ColorGradingLutGpu> current_;
    std::string key_;
};
} // namespace azurerender
