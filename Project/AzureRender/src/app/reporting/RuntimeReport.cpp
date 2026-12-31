#include "app/reporting/RuntimeReport.hpp"

#include "app/EngineKernel.hpp"
#include "app/SceneUpscalingReport.hpp"
#include "app/reporting/GameObservation.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "render/RenderQuality.hpp"
#include "render/SceneMultisampling.hpp"
#include "render/ViewSampling.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"

#include <nlohmann/json.hpp>

namespace azurerender::reporting {
nlohmann::json session(const SceneDocument& scene, const RuntimeServices& services,
                       const PresentationRuntime* presentation, SessionTotals totals) {
    nlohmann::json data;
    data["scene"] = scene.sceneId;
    auto& nodes = data["nodes"] = nlohmann::json::array();
    for (const auto& node : scene.nodes)
        nodes.push_back({{"id", node.id}, {"translation", node.translation}, {"visible", node.visible}});
    data["levelRevision"] = services.levels ? services.levels->revision() : 0;
    data["fixedSteps"] = services.game ? services.game->steps() : 0;
    data["simulationMilliseconds"] = services.game ? services.game->simulationMilliseconds() : 0.0;
    data["activeScripts"] = services.scripts ? services.scripts->activeCount() : 0;
    data["scriptErrors"] = services.scripts ? services.scripts->errors() : std::vector<std::string>{};
    data["uiDrawCalls"] = totals.uiDraws;
    data["animationFrames"] = totals.animationFrames;
    data["audioStarts"] = totals.audioStarts;
    data["presentationErrors"] = totals.errors;
    auto& animations = data["animations"] = nlohmann::json::array();
    if (presentation)
        for (const auto& frame : presentation->animations()) animations.push_back(animation(frame));
    return data;
}

void appendView(nlohmann::json& data, const ViewSummary& view) {
    if (view.renderer) {
        data["renderer"] = std::string(view.renderer->name());
        if (const auto* state = view.renderer->sceneState())
            data["renderProgress"] = {{"samples", state->accumulatedSamples}, {"target", state->targetSamples}};
    }
    data["sceneUpscaling"] = sceneUpscalingReport(view.upscaling);
    data["bloomPyramid"] = view.screen.bloom.report(view.effective.bloom);
    const auto* msaa = view.sampling.multisample();
    data["renderQuality"] = renderQualityReport(
        view.registry, view.effective.antiAliasing, msaa ? static_cast<std::uint32_t>(msaa->samples()) : 1U,
        msaa ? msaa->allocatedByteSize() : 0, view.sampling.multisampleFallback(), view.sharedLighting);
    data["mainLightShadow"] = mainLightShadowReport(view.shadow);
    data["mainLightShadowFilter"] = mainLightShadowFilterReport(view.shadow, view.effective.shadow.filter);
}
} // namespace azurerender::reporting
