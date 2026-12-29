#pragma once

#include "render/RenderTargetPool.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {

// View-specific policy. One prepared sample source can be reused by a second
// scene without enabling multisampling on the currently displayed scene.
struct ViewSamplePolicy {
    VkRenderPass scenePass{};
    std::shared_ptr<const rhi::RenderPassDesc> description;
    unsigned samples = 4;
    bool requiresStencil = false;
    bool allowStencil = false;
    bool reuseAttachments = false;
    bool sharedLighting = false;
};

class ViewSampling final {
public:
    using PassLease = SceneMultisampling::SourcePassLease;

    void prepareTemporal(const RenderTargetPool&, RenderContext&, bool requested, bool supportsMotion);
    void prepareRaster(const RenderTargetPool&, RenderContext&, const ViewSamplePolicy&,
                       bool supportsMultisample, const PassLease& previous = {});
    void publish(const RenderContext&, bool supportsMultisample);
    void bind(RenderContext&, const ViewSamplePolicy&) const;
    void reset() noexcept;

    bool temporalRequested() const noexcept { return temporalRequested_; }
    bool multisampleRequested() const noexcept { return multisampleRequested_; }
    const std::string& temporalFallback() const noexcept { return temporalFallback_; }
    const std::string& multisampleFallback() const noexcept { return multisampleFallback_; }
    SceneMultisampling* multisample() const noexcept { return enabled_ ? samples_.get() : nullptr; }
    TemporalReconstruction* temporal() const noexcept { return temporal_.get(); }
    MotionVectorTarget* motion() const noexcept { return temporal_ ? &temporal_->motion() : nullptr; }
    std::uint64_t historyBytes() const noexcept {
        return temporal_ ? temporal_->byteSize() - temporal_->motion().byteSize() : 0;
    }

private:
    static void bindSource(RenderContext&, const ViewSamplePolicy&, SceneMultisampling*);
    std::unique_ptr<TemporalReconstruction> temporal_;
    std::unique_ptr<SceneMultisampling> samples_;
    bool temporalRequested_ = false, multisampleRequested_ = false, enabled_ = false;
    std::string temporalFallback_, multisampleFallback_, allocationError_;
};
} // namespace azurerender
