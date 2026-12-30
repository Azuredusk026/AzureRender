#pragma once

#include "extensions/ISceneRenderer.hpp"
#include "render/RenderTargetPool.hpp"
#include "render/RendererProfile.hpp"
#include "render/RenderGraphBlackboard.hpp"

namespace azurerender {

struct ScreenFrameInput;
struct ScreenConfiguration;
struct ScreenStatus;
class ScreenFeatures;
class RenderViewOutput;

struct ViewFrameInput {
    const SceneFrameData& frame;
    RenderContext& context;
    const RenderTargetPool& targets;
    ISceneRenderer* scene = nullptr;
    SceneMultisampling* multisampling = nullptr;
    TemporalReconstruction* temporal = nullptr;
    std::optional<std::size_t> cameraSlot;
    std::optional<std::uint64_t> shadowHistory;
    const ScreenFrameInput* screen = nullptr;
    RenderViewOutput* offscreen = nullptr;
    std::string label() const { return cameraSlot ? "view-" + std::to_string(*cameraSlot) : "main"; }
};

struct RenderedView {
    SceneGraphResources resources{};
    RenderGraph::ResourceId displayMask = UINT32_MAX;
    unsigned displayHistory = 0;
    bool temporal = false;
    std::size_t scenePassCount = 0;
    RenderGraph::ResourceId output = UINT32_MAX;
};

// View-specific state is never shared between simultaneously scheduled cameras.
// The caller retains the scene, context and frame targets until the graph retires.
class ViewRenderer final {
public:
    // Default screen views follow the scene and layer inputs. Supplying a
    // profile, either here or via configure(), fixes the feature selection.
    ViewRenderer();
    explicit ViewRenderer(RendererProfile profile);
    ~ViewRenderer();
    ViewRenderer(ViewRenderer&&) noexcept;
    ViewRenderer& operator=(ViewRenderer&&) noexcept;
    const RendererProfile& profile() const noexcept { return profile_; }
    void configure(RendererProfile profile);
    void openScreen(const RenderContext&, const RenderTargetPool&, const ScreenConfiguration&);
    void closeScreen() noexcept;
    const ScreenStatus& screenStatus() const noexcept;
    void prepareFrame(const ViewFrameInput&);
    // Resolve the same set of participants that prepared this candidate.
    void submitted(const ViewFrameInput&, std::uint64_t) noexcept;
    void abandoned(const ViewFrameInput&) noexcept;
    RenderedView renderFrame(const ViewFrameInput&, RenderGraph&);

private:
    RendererProfile profile_;
    bool automatic_ = true;
    std::unique_ptr<ScreenFeatures> screen_;
};
} // namespace azurerender
