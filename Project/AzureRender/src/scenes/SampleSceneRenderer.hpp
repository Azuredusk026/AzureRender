#pragma once

#include "extensions/ISceneRenderer.hpp"
#include "render/sky/SkyPass.hpp"
#include "scenes/SampleRenderFeatures.hpp"

namespace azurerender {

enum class SampleSceneMode { Legacy, ClearColor, FeatureColor };

// Empty scenes retain the shared world-oriented sky and host attachments.
class SampleSceneRenderer final : public ISceneRenderer {
public:
    explicit SampleSceneRenderer(SampleSceneMode mode = SampleSceneMode::Legacy) : mode_(mode) {}
    [[nodiscard]] std::string_view name() const noexcept override {
        return mode_ == SampleSceneMode::Legacy ? "sample" : kSampleFeaturePipeline;
    }
    [[nodiscard]] SceneRendererCapabilities capabilities() const override;
    void onLoad(const RenderContext& context) override;
    bool reuseScene(const RenderContext& context) override;
    void onSwapchainRecreate(const RenderContext& context) override;
    void updateFrame(const SceneFrameData& frame) override;
    void recordScene(const RenderContext& context) override;
    void registerPasses(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context) override;
    void registerStagePasses(RenderFeatureStage stage, RenderGraph& graph, const SceneGraphResources& resources,
                             const RenderContext& context, RenderGraphBlackboard& board) override;
    void onUnload(const RenderContext& context) override;

private:
    SampleSceneMode mode_;
    SkyPass sky_;
    bool loaded_ = false;
};

}  // namespace azurerender
