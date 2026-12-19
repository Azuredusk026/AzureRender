#pragma once

#include "rhi/ScopedShaderModule.hpp"

#include <filesystem>

namespace azurerender {

// Reuse one vertex module while building synchronous fullscreen pipelines.
// The caller owns returned pipelines, render passes and pipeline layouts.
class FullscreenTriangle final {
public:
    FullscreenTriangle(rhi::IRhi& backend, std::filesystem::path directory);

    [[nodiscard]] static rhi::GraphicsPipelineDesc target(
        VkPipelineLayout layout, VkRenderPass pass, std::uint32_t colorAttachments = 1);

    [[nodiscard]] VkPipeline create(const std::filesystem::path& fragment,
                                    rhi::GraphicsPipelineDesc description) const;

private:
    rhi::IRhi& backend_;
    std::filesystem::path directory_;
    rhi::ScopedShaderModule vertex_;
};

} // namespace azurerender
