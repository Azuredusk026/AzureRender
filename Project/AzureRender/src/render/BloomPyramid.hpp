#pragma once

#include "render/RenderGraph.hpp"
#include "rhi/Rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace azurerender {
class ComputeProgram;

// Level zero is a half-resolution bright pass. Padding belongs to the
// right and bottom edges only, so odd-sized sources keep every pixel.
struct BloomLayout {
    static constexpr unsigned maxLevels = 6;
    VkExtent2D source{};
    VkExtent2D base{};
    unsigned levels = 0;
    VkDeviceSize bytes = 0;
    [[nodiscard]] VkExtent2D extent(unsigned level) const;
};

[[nodiscard]] BloomLayout bloomLayout(VkExtent2D source, unsigned requested, unsigned frames);

// Wide scatter describes the energy reaching the coarsest image rather than
// a per-step blend. Convert it once when preparing the display pass.
[[nodiscard]] float bloomLevelSpread(float scatter, unsigned levels, bool wide);

// A view may select its bright-pass signal independently of the blur kernel.
// FilterDefault preserves the established tent / wide extraction pairing.
enum class BloomExtraction { FilterDefault, PerChannel, Peak };
// Reweight spatial taps by the peak radiance before thresholding.
// Alpha in the private pyramid carries the peak, never surface opacity.
enum class BloomReduction { Spatial, Karis };

// The source view and every output mip are bound once for each swapchain
// image. Only the threshold, strength and choice of path vary per frame.
class BloomPyramid final {
public:
    struct Inputs {
        unsigned count = 0;
        std::array<RenderGraph::ResourceId, BloomLayout::maxLevels> images{};
        void sample(RenderGraph& graph, RenderGraph::PassId pass) const;
    };
    BloomPyramid(rhi::IRhi& backend, VkExtent2D source, unsigned requested, VkDeviceSize budget,
                 const std::vector<VkImageView>& sources, const std::vector<char>& code, bool wide = false);
    ~BloomPyramid();
    BloomPyramid(const BloomPyramid&) = delete;
    BloomPyramid& operator=(const BloomPyramid&) = delete;

    [[nodiscard]] const BloomLayout& layout() const { return layout_; }
    ComputeProgram& program() noexcept { return *pipeline_; }
    [[nodiscard]] VkDeviceSize allocatedBytes() const { return allocated_; }
    [[nodiscard]] bool wide() const { return wide_; }
    [[nodiscard]] VkImageView view(unsigned slot) const { return slots_.at(slot).all; }
    [[nodiscard]] VkSampler sampler() const { return linear_; }
    [[nodiscard]] Inputs schedule(RenderGraph& graph, unsigned slot, RenderGraph::ResourceId source,
                                  float threshold, float softKnee = 0.F,
                                  BloomExtraction signal = BloomExtraction::FilterDefault,
                                  BloomReduction reduction = BloomReduction::Spatial) const;
private:
    struct Level {
        VkImageView view{};
        VkDescriptorSet set{};
    };
    struct Slot {
        VkImageView source{};
        rhi::GpuImage image{};
        VkImageView all{};
        std::array<Level, BloomLayout::maxLevels> mip{};
    };

    void release() noexcept;
    rhi::IRhi& backend_;
    BloomLayout layout_;
    bool wide_ = false;
    VkDeviceSize allocated_ = 0;
    std::vector<Slot> slots_;
    VkSampler linear_{};
    VkDescriptorSetLayout descriptors_{};
    VkDescriptorPool pool_{};
    VkPipelineLayout layoutHandle_{};
    std::unique_ptr<ComputeProgram> pipeline_;
};

} // namespace azurerender
