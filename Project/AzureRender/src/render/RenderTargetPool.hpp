#pragma once

#include "render/SceneMultisampling.hpp"
#include "render/TemporalReconstruction.hpp"
#include "rhi/IGpuAllocator.hpp"

namespace azurerender {

struct RenderContext;

struct RenderTargetLayout {
    VkExtent2D extent{};
    VkFormat color{}, depth{}, normal{};
    bool stencil = false;
    bool transferSource = false;
};

struct SceneTarget {
    rhi::GpuImage color{}, depth{}, normal{}, mask{};
    VkImageView colorView{}, depthView{}, normalView{}, maskView{}, stencilView{};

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
    std::vector<SceneTarget> slots_;
};
} // namespace azurerender
