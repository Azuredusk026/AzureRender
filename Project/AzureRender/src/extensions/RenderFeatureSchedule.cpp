#include "extensions/RenderFeatureSchedule.hpp"
#include "extensions/ISceneRenderer.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender {
void RenderFeatureSchedule::declare(ISceneRenderer& scene, RenderGraph& graph,
                                    const SceneGraphResources& resources, const RenderContext& context,
                                    RenderGraphBlackboard& board, std::optional<RenderFeatureStage> only,
                                    const std::vector<std::unique_ptr<IExecutableRenderFeature>>& extensions) {
    declarations_.clear();
    const auto* builtins = scene.sceneFeatures();
    for (const auto [stage, event] : kRenderStageEvents) {
        if (only && *only != stage) continue;
        const auto append = [&](IExecutableRenderFeature* feature) {
            if (!feature) throw std::logic_error("Empty feature in a view schedule");
            if (feature->participatesIn(stage))
                declarations_.push_back({feature->passEvent(stage), stage, feature});
        };
        if (builtins) {
            for (auto* feature : *builtins) append(feature);
        } else {
            declarations_.push_back({event, stage, nullptr});
        }
        for (const auto& feature : extensions) append(feature.get());
    }
    std::stable_sort(declarations_.begin(), declarations_.end(),
                     [](const auto& a, const auto& b) { return a.event < b.event; });
    for (const auto& entry : declarations_) {
        if (entry.feature)
            entry.feature->declareStagePasses(entry.stage, graph, resources, context, board);
        else
            scene.registerStagePasses(entry.stage, graph, resources, context, board);
    }
}
} // namespace azurerender
