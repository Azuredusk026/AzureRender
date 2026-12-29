#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include <memory>
#include <optional>
#include <vector>

namespace azurerender {
class ISceneRenderer;

// A view reuses its declaration storage. Graph dependencies still determine
// execution order and whether work survives dead-pass elimination.
class RenderFeatureSchedule final {
public:
    void declare(ISceneRenderer& scene, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                 RenderGraphBlackboard&, std::optional<RenderFeatureStage> only = {},
                 const std::vector<std::unique_ptr<IExecutableRenderFeature>>& extensions = {});

private:
    struct Declaration {
        RenderPassEvent event;
        RenderFeatureStage stage;
        IExecutableRenderFeature* feature;
    };
    std::vector<Declaration> declarations_;
};
} // namespace azurerender
