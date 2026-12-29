#pragma once

#include "extensions/ISceneRenderer.hpp"
#include "render/RenderTargetPool.hpp"
#include "render/RendererProfile.hpp"
#include "render/RenderGraphBlackboard.hpp"

namespace azurerender {

struct ViewFrameInput {
    const SceneFrameData& frame;
    RenderContext& context;
    const RenderTargetPool& targets;
    ISceneRenderer* scene = nullptr;
    SceneMultisampling* multisampling = nullptr;
    TemporalReconstruction* temporal = nullptr;
    std::optional<std::size_t> cameraSlot;
    std::optional<std::uint64_t> shadowHistory;
    std::string label() const { return cameraSlot ? "view-" + std::to_string(*cameraSlot) : "main"; }
};

struct RenderedView {
    SceneGraphResources resources{};
    RenderGraph::ResourceId displayMask = UINT32_MAX;
    unsigned displayHistory = 0;
    bool temporal = false;
};

// View-specific state is never shared between simultaneously scheduled cameras.
// The caller retains the scene, context and frame targets until the graph retires.
class ViewRenderer final {
public:
    explicit ViewRenderer(RendererProfile profile = RendererProfile::named("standard-3d"));
    const RendererProfile& profile() const noexcept { return profile_; }
    void configure(RendererProfile profile);
    RenderedView renderFrame(const ViewFrameInput&, RenderGraph&);

private:
    RendererProfile profile_;
};
} // namespace azurerender
