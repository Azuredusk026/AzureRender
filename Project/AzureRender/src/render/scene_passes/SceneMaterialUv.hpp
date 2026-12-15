#pragma once

#include "assets/GltfLoader.hpp"
#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace rhi {
class IRhi;
struct GraphicsPipelineDesc;
}

// Only the render thread mutates the registry. Recording workers use select().
class SceneMaterialUv {
public:
    using ShaderPaths = std::vector<std::pair<VkShaderModule, std::string>>;

    SceneMaterialUv() = default;
    SceneMaterialUv(const SceneMaterialUv&) = delete;
    SceneMaterialUv& operator=(const SceneMaterialUv&) = delete;
    ~SceneMaterialUv() { reset(); }

    void initialize(rhi::IRhi& backend, bool referenceCamera);
    void requireClass(AssetMaterialClass materialClass);
    [[nodiscard]] bool needed() const noexcept { return classes_ != 0; }
    [[nodiscard]] std::vector<char> readVertexProgram(const std::string& path) const;
    [[nodiscard]] VkShaderModule createShader(const std::string& path);
    [[nodiscard]] bool releaseShader(VkShaderModule module);
    [[nodiscard]] const ShaderPaths& shaderPaths() const noexcept { return paths_; }

    // The caller owns the original. Each mapping stores either a borrowed
    // original or a UV variant owned exclusively by this registry.
    void prepare(VkPipeline original, const rhi::GraphicsPipelineDesc& desc);
    [[nodiscard]] VkPipeline select(const AssetMaterial& material, VkPipeline original) const {
        if ((material.materialFeatures & MaterialFeatureMirroredCoarseUv) == 0) return original;
        return mirroredPipeline(original);
    }
    void releaseVariants() noexcept;
    void reset() noexcept;

private:
    [[nodiscard]] VkPipeline mirroredPipeline(VkPipeline original) const;
    rhi::IRhi* backend_ = nullptr;
    ShaderPaths paths_;
    std::vector<std::pair<VkPipeline, VkPipeline>> variants_;
    std::uint32_t classes_ = 0;
    bool referenceCamera_ = false;
};
} // namespace azurerender
