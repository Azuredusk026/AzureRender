#pragma once
#include "extensions/ISceneRenderer.hpp"
#include "render/sky/SkyPass.hpp"
#include "scenes/SampleRenderFeatures.hpp"

namespace azurerender::test {
// Two independent pipeline layouts in one render pass. Keep the colour
// assertion independent of mesh permutations and cold driver compilation.
class SkyCardRenderer final : public ISceneRenderer {
public:
    std::string_view name() const noexcept override { return "test-sky"; }
    SceneRendererCapabilities capabilities() const override {
        SceneRendererCapabilities caps;
        caps.diagnosticViewNames = {"Beauty"};
        return caps;
    }
    void onLoad(const RenderContext& context) override {
        card_.sky.mode = SkyMode::Solid;
        card_.sky.color = {.25F, .25F, .25F};
        sky_.load(context);
        try {
            front_.load(context.deviceContext(), context.viewContext(), &card_.sky);
        } catch (...) {
            sky_.release();
            throw;
        }
    }
    void onSwapchainRecreate(const RenderContext& context) override {
        onUnload(context);
        onLoad(context);
    }
    void updateFrame(const SceneFrameData& frame) override {
        sky_.update(frame);
        auto next = frame;
        next.renderSettings = &card_;
        front_.update(next);
    }
    void recordScene(const RenderContext& c) override {
        auto& cmd = *c.commands;
        recordSampleShadow(c, cmd);
        VkClearValue black{}, depth{};
        depth.depthStencil = {1.F, 0};
        rhi::RenderPassBeginDesc pass{c.sceneRenderPass, c.sceneFramebuffer, c.renderExtent, {black, depth, black}};
        if (c.displayMaskEnabled) pass.clearValues.push_back(sceneDisplayMaskClearValue());
        cmd.beginFullExtentPass(pass);
        sky_.draw(cmd);
        cmd.setScissor({12, 12}, {26, 18});
        front_.draw(cmd);
        cmd.endRenderPass();
    }
    void onUnload(const RenderContext&) override {
        front_.release();
        sky_.release();
    }

private:
    SkyPass sky_, front_;
    RenderSettings card_;
};
} // namespace azurerender::test
