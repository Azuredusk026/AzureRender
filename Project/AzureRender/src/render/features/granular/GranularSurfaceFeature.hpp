#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include <memory>

namespace azurerender {
class GranularSurfaceFeature final : public IExecutableRenderFeature {
public:
    GranularSurfaceFeature();
    ~GranularSurfaceFeature() override;
    std::string_view name() const noexcept override { return "environment.granular-surface"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == stage() || phase == RenderFeatureStage::ComputePrepass;
    }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void resize(const RenderContext&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override;
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&,
                            const RenderContext&, RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;
private:
    struct View;
    std::unique_ptr<View> view_;
};
} // namespace azurerender
