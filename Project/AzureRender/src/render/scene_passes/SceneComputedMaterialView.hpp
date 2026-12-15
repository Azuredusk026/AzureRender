#pragma once

#include "assets/GltfLoader.hpp"
#include "render/ComputedMaterialView.hpp"
#include <vulkan/vulkan.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace rhi {
class IRhi;
struct GraphicsPipelineDesc;
}

struct SceneMaterialViewPolicies {
    void observe(const AssetMaterial& material) noexcept;
    std::uint8_t ordinary = 0;
    std::array<std::uint8_t, unsigned(AssetMaterialClass::Showcase) + 1> classes{};
};

struct SceneMaterialViewConfig {
    ComputedMaterialViewCapabilities capabilities{};
    ComputedMaterialViewProfile profile = ComputedMaterialViewProfile::All;
    std::string fallback;
};

struct SceneMaterialViewInputs {
    VkPhysicalDevice device;
    bool depthTest, quadControl, bindless, singleSample, referenceUv, referenceCamera;
    bool irradianceClipmap, probeField, objectShadow;
};

SceneMaterialViewConfig querySceneMaterialView(const SceneMaterialViewInputs& inputs);

// The render thread prepares aliases and retires them after GPU completion.
// Recording workers borrow immutable mappings and update only atomic counters.
class SceneComputedMaterialView {
public:
    using ShaderPaths = std::vector<std::pair<VkShaderModule, std::string>>;
    struct Diagnostics {
        std::size_t pipelines;
        bool frameEligible;
        std::uint64_t requests, selections;
        std::string fallback;
    };

    SceneComputedMaterialView() = default;
    SceneComputedMaterialView(const SceneComputedMaterialView&) = delete;
    SceneComputedMaterialView& operator=(const SceneComputedMaterialView&) = delete;
    ~SceneComputedMaterialView() { reset(); }

    void initialize(rhi::IRhi& backend, SceneMaterialViewConfig config,
                    const SceneMaterialViewPolicies& policies, std::size_t frameCount);
    void prepare(VkPipeline original, const rhi::GraphicsPipelineDesc& desc, const ShaderPaths& paths);
    void updateFrame(std::size_t slot, bool depthAvailable, const ComputedMaterialViewInputs& inputs);
    [[nodiscard]] VkPipeline select(VkPipeline original, std::size_t slot) const;
    [[nodiscard]] Diagnostics diagnostics(std::size_t slot) const;
    void reset() noexcept;

private:
    void releaseAliases() noexcept;
    rhi::IRhi* backend_ = nullptr;
    SceneMaterialViewConfig config_;
    SceneMaterialViewPolicies policies_;
    std::vector<std::uint8_t> eligible_;
    std::vector<std::pair<VkPipeline, VkPipeline>> aliases_;
    mutable std::atomic<std::uint64_t> requests_{0}, selections_{0};
};
} // namespace azurerender
