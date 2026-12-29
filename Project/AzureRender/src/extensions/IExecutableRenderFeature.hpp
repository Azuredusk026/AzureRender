#pragma once

#include "extensions/IRenderFeature.hpp"
#include "extensions/RenderFeatureStage.hpp"
#include "render/RenderGraphBlackboard.hpp"
#include "render/UniversalResourceData.hpp"

namespace azurerender {

class RenderGraph;
struct RenderContext;
struct SceneFrameData;

// One instance belongs to one open view. The owner serializes lifecycle and
// preparation with recording and keeps resources alive until submissions retire.
class IExecutableRenderFeature : public IRenderFeature {
public:
    [[nodiscard]] virtual RenderFeatureStage stage() const noexcept {
        return RenderFeatureStage::AfterScene;
    }

    [[nodiscard]] virtual bool supportsMultisampleShading() const noexcept { return true; }
    [[nodiscard]] virtual bool participatesIn(RenderFeatureStage phase) const noexcept { return phase == stage(); }
    // One hint per participating stage, including multi-stage features.
    [[nodiscard]] virtual RenderPassEvent passEvent(RenderFeatureStage phase) const noexcept {
        return defaultPassEvent(phase);
    }

    virtual void attach(const RenderContext& context) = 0;
    virtual void resize(const RenderContext&) {}
    virtual void prepare(const SceneFrameData& frame) = 0;
    virtual void onFrameSubmitted(std::uint64_t) noexcept {}
    virtual void onFrameAbandoned() noexcept {}

    // Events determine declaration order. The graph determines execution
    // order from resource uses and explicitly declared pass dependencies.
    virtual void declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                               const RenderContext& context, RenderGraphBlackboard& viewResources) = 0;

    virtual void declareStagePasses(RenderFeatureStage, RenderGraph& graph, const SceneGraphResources& resources,
                                    const RenderContext& context, RenderGraphBlackboard& viewResources) {
        declarePasses(graph, resources, context, viewResources);
    }

    // Also runs after a partially completed attach. Resources acquired before
    // an attach failure must be releasable here.
    virtual void detach(const RenderContext& context) noexcept = 0;
};

}  // namespace azurerender
