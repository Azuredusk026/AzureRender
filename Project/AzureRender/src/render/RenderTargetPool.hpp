#pragma once

#include "render/SceneMultisampling.hpp"
#include "render/TemporalReconstruction.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "rhi/Rhi.hpp"

namespace azurerender {

struct RenderContext;

struct RenderTargetLayout {
    VkExtent2D extent{};
    VkFormat color{}, depth{}, normal{};
    bool stencil = false;
    bool transferSource = false;
};

// The render pass may span several viewport sizes. Its framebuffers
// always retire with the individual image slots in RenderTargetPool.
class SceneRasterPass final {
public:
    SceneRasterPass(rhi::IRhi&, const RenderTargetLayout&, bool clearStencil);
    ~SceneRasterPass();
    SceneRasterPass(const SceneRasterPass&) = delete;
    SceneRasterPass& operator=(const SceneRasterPass&) = delete;

    VkRenderPass handle() const noexcept { return handle_; }
    const std::shared_ptr<const rhi::RenderPassDesc>& description() const noexcept { return description_; }
    bool matches(rhi::IRhi&, const RenderTargetLayout&, bool clearStencil) const noexcept;

private:
    rhi::IRhi& backend_;
    std::shared_ptr<const rhi::RenderPassDesc> description_;
    VkRenderPass handle_{};
};

struct SceneTarget {
    rhi::GpuImage color{}, depth{}, normal{}, mask{};
    VkImageView colorView{}, depthView{}, normalView{}, maskView{}, stencilView{};
    VkFramebuffer framebuffer{};

    VkImageView depthAttachment() const noexcept { return stencilView ? stencilView : depthView; }
    void bind(RenderContext& context) const;
};

// One pool per surface generation. A slot is reusable after its image fence.
// Consumers and framebuffers retire before the pool, the RHI retires last.
class RenderTargetPool final {
public:
    RenderTargetPool(rhi::IRhi&, rhi::IGpuAllocator&, RenderTargetLayout, std::size_t slots);
    ~RenderTargetPool();
    RenderTargetPool(const RenderTargetPool&) = delete;
    RenderTargetPool& operator=(const RenderTargetPool&) = delete;

    const SceneTarget& at(std::size_t index) const { return slots_.at(index); }
    static VkFormat depthFormat(const rhi::IRhi&, bool stencil = false);
    using RasterPass = std::shared_ptr<const SceneRasterPass>;
    RasterPass prepareRasterPass(bool clearStencil, RasterPass reuse = {});
    std::size_t size() const noexcept { return slots_.size(); }
    std::vector<VkImageView> colorViews() const;
    std::vector<VkImageView> depthViews() const;
    std::unique_ptr<TemporalReconstruction> temporal(const std::string& shaderDirectory,
                                                      MotionVectorTarget* sharedMotion = nullptr) const;
    std::unique_ptr<SceneMultisampling> multisample(const RenderContext&, std::uint32_t samples,
        bool allowStencil, SceneMultisampling::SourcePassLease previous = {}) const;

private:
    void release() noexcept;
    rhi::IRhi& rhi_;
    rhi::IGpuAllocator& allocator_;
    RenderTargetLayout layout_;
    RasterPass raster_;
    std::vector<SceneTarget> slots_;
};
} // namespace azurerender
