#pragma once

#include "extensions/IRenderFeature.hpp"
#include "render/RenderGraphBlackboard.hpp"

namespace azurerender {

class RenderGraph;
struct RenderContext;
struct SceneFrameData;
struct SceneGraphResources;

enum class RenderFeatureStage { BeforeScene, AfterScene };

// One instance belongs to one open view. The owner serializes lifecycle and
// preparation with recording and keeps resources alive until submissions retire.
class IExecutableRenderFeature : public IRenderFeature {
public:
    [[nodiscard]] virtual RenderFeatureStage stage() const noexcept {
        return RenderFeatureStage::AfterScene;
    }

    virtual void attach(const RenderContext& context) = 0;
    virtual void resize(const RenderContext&) {}
    virtual void prepare(const SceneFrameData& frame) = 0;

    // Stages determine declaration order. The graph determines execution
    // order from resource uses and explicitly declared pass dependencies.
    virtual void declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                               const RenderContext& context, RenderGraphBlackboard& viewResources) = 0;

    // Also runs after a partially completed attach. Resources acquired before
    // an attach failure must be releasable here.
    virtual void detach(const RenderContext& context) noexcept = 0;
};

}  // namespace azurerender
