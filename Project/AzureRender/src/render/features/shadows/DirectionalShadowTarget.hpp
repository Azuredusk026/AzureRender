#pragma once
#include "render/MainLightShadowLayout.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "rhi/Rhi.hpp"

namespace azurerender {
struct RenderContext;

// Camera-owned resources. Neither the window nor the render graph owns
// the depth attachment; all imported views borrow this generation.
struct ShadowTargetLayout {
    VkFormat format;
    std::uint32_t size;
    std::uint32_t cascades;
    MainLightShadowFilter filter;
    bool transferSource = false;
};

class DirectionalShadowTarget final {
public:
    DirectionalShadowTarget(rhi::IRhi&, rhi::IGpuAllocator&, ShadowTargetLayout);
    ~DirectionalShadowTarget();
    DirectionalShadowTarget(const DirectionalShadowTarget&) = delete;
    DirectionalShadowTarget& operator=(const DirectionalShadowTarget&) = delete;

    void bind(RenderContext&) const noexcept;
    static rhi::RenderPassDesc describe(VkFormat);
    static rhi::SamplerDesc samplerDescription();

private:
    void release() noexcept;
    rhi::IRhi& backend_;
    rhi::IGpuAllocator& allocator_;
    ShadowTargetLayout layout_;
    rhi::GpuImage image_{};
    VkImageView view_{};
    VkRenderPass pass_{};
    VkFramebuffer framebuffer_{};
    VkSampler sampler_{};
};
} // namespace azurerender
