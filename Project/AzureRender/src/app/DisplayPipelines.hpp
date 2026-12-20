#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <filesystem>

namespace azurerender {
namespace rhi {
class IRhi;
}

struct PostProcessPushConstants {
    float strength = 0.40F;
    float depthThreshold = 0.18F;
    float normalThreshold = 0.20F;
    float diagnosticView = 0.0F;
    float exposureEv = 0.0F;
    std::uint32_t gradeFlags = 1; // bit 0: tone map, bit 1: isolate bloom
    float bloomStrength = 0.16F;
    std::uint32_t sourceJitterPixels = 0;
    std::array<float, 4> outlineColor{0.008F, 0.013F, 0.022F, 1.0F};
    std::array<float, 4> gradeParameters{1.0F, 1.0F, 1.05F, 0.0F};
    std::array<float, 4> gradeTint{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 3> sampling{1, .1F, 100};
    std::uint32_t lensDispersion = 0;
    // Dimension (0 disables lookup), exposure multiplier, input domain, output encoding.
    std::array<float, 4> colorGradingLut{0, 1, 0, 0};
    // .xyz pack half2(lift, gamma) per channel, .w stores floatBitsToUint(vignetteOuter).
    std::array<std::uint32_t, 4> liftGammaVignette{0x3C000000U, 0x3C000000U, 0x3C000000U, 0x3F933333U};
};
static_assert(sizeof(PostProcessPushConstants) == 128);

// Owns the display pipelines and layouts for one swapchain generation.
// The host retires submissions before releasing this object and its backend.
class DisplayPipelines final {
public:
    struct Targets {
        VkDescriptorSetLayout descriptors;
        VkRenderPass grade;
        VkRenderPass output;
        bool showcase;
    };

    DisplayPipelines(rhi::IRhi& backend, const std::filesystem::path& directory, Targets targets);
    ~DisplayPipelines();
    DisplayPipelines(const DisplayPipelines&) = delete;
    DisplayPipelines& operator=(const DisplayPipelines&) = delete;

    [[nodiscard]] VkPipelineLayout postLayout() const noexcept { return postLayout_; }
    [[nodiscard]] VkPipeline grade() const noexcept { return grade_; }
    [[nodiscard]] VkPipeline noise() const noexcept { return noise_; }
    [[nodiscard]] VkPipeline hud() const noexcept { return hud_; }

private:
    void release() noexcept;
    rhi::IRhi& backend_;
    VkPipelineLayout postLayout_{}, hudLayout_{};
    VkPipeline grade_{}, hud_{}, noise_{};
};

} // namespace azurerender
