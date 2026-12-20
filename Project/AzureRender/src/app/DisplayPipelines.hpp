#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <filesystem>

namespace azurerender {
namespace rhi {
class IRhi;
class ICommandRecorder;
} // namespace rhi

struct RenderSettings;
enum class ColorGradingInputDomain : std::uint32_t;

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

    enum class Bloom { Scene, Disabled, Isolated };
    struct Grade {
        std::uint32_t lutDimension;
        ColorGradingInputDomain lutDomain;
        float displayMask; // 0 disables masking, 1 samples this frame, 2 and 3 select history.
        bool encodeSrgb;
        Bloom bloom = Bloom::Scene;
    };

    DisplayPipelines(rhi::IRhi& backend, const std::filesystem::path& directory, Targets targets);
    ~DisplayPipelines();
    DisplayPipelines(const DisplayPipelines&) = delete;
    DisplayPipelines& operator=(const DisplayPipelines&) = delete;

    // Record within the caller's active grade or output pass.
    void recordGrade(rhi::ICommandRecorder& commands, VkDescriptorSet scene, const RenderSettings& settings,
                     Grade options) const;
    void recordNoise(rhi::ICommandRecorder& commands, float opacity, float seconds, VkExtent2D extent) const;
    void recordHud(rhi::ICommandRecorder& commands, VkBuffer vertices, VkDeviceSize offset,
                   std::uint32_t count) const;

  private:
    void release() noexcept;
    rhi::IRhi& backend_;
    VkPipelineLayout postLayout_{}, hudLayout_{};
    VkPipeline grade_{}, hud_{}, noise_{};
};

} // namespace azurerender
