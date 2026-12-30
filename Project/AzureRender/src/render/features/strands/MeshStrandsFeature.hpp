#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "extensions/IStudioLightReceiver.hpp"
#include <memory>

namespace azurerender {

class MeshStrandsFeature final : public IExecutableRenderFeature {
public:
    MeshStrandsFeature();
    ~MeshStrandsFeature() override;
    std::string_view name() const noexcept override { return "mesh.strands"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::Transparent; }
    std::vector<std::string> capabilities() const override { return {kPerFrameStudioLight}; }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;
private:
    struct View;
    std::unique_ptr<View> view_;
};
} // namespace azurerender
