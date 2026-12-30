#pragma once

#include "render/RenderViewOutput.hpp"
#include "render/ViewSampling.hpp"
#include "render/features/shadows/DirectionalShadowTarget.hpp"

namespace azurerender {

// Private attachments for one offscreen generation. Construct this object
// before open() so every partial allocation is covered by its destructor.
class OffscreenSurface final {
public:
    OffscreenSurface() = default;
    ~OffscreenSurface();
    OffscreenSurface(const OffscreenSurface&) = delete;
    OffscreenSurface& operator=(const OffscreenSurface&) = delete;
    void open(RenderContext&, const RenderViewDescriptor&, const RendererProfile&, const SceneRendererCapabilities&);
    VkImage sampleImage() const { return output ? output->image().image : targets->at(0).depth.image; }
    VkImageView sampleView() const { return output ? output->view() : targets->at(0).depthView; }
    std::unique_ptr<RenderTargetPool> targets;
    ViewSampling sampling;
    std::unique_ptr<RenderViewOutput> output;

private:
    rhi::IRhi* backend_ = nullptr;
    std::unique_ptr<DirectionalShadowTarget> shadow_;
    VkSampler colorSampler_{};
};
} // namespace azurerender
