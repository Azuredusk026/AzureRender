#include "render/SceneInstanceSnapshot.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {
SceneDrawPolicy SceneDrawPolicy::resolve(const RenderSettings& settings, MainLightShadowFilter fallback,
                                         std::uint32_t isolation, std::uint32_t effect, bool effectEnabled) {
    SceneDrawPolicy policy;
    policy.isolation = isolation;
    policy.effect = effect;
    policy.effectEnabled = effectEnabled;
    policy.sceneLightingEnabled = settings.sceneLightingEnabled;
    policy.silhouetteOutlineEnabled = settings.silhouetteOutlineEnabled;
    policy.platformEnabled = settings.characterPresentation.platformEnabled;
    policy.backgroundEnabled = settings.characterPresentation.backgroundEnabled;
    policy.antiAliasing = settings.antiAliasing;
    policy.renderPath = static_cast<std::uint32_t>(settings.renderPath);
    policy.diagnosticView = settings.diagnosticView;
    policy.morphWeights = settings.morphWeights;
    policy.outlineWidthPixels = settings.outline.silhouetteWidthPixels;
    policy.shadowFilter = settings.shadow.resolve(fallback);
    // Static draw reuse excludes even a zero-strength SSR request. The depth
    // producer only needs scene color when reflection sampling can run.
    policy.reflectionRequested = settings.screenSpaceReflection.enabled;
    policy.reflectionColor = screenSpaceReflectionActive(settings.screenSpaceReflection,
        settings.sceneLightingEnabled, isolation, effect != 5 || effectEnabled);
    policy.skyMaterial = settings.sky.material;
    return policy;
}
} // namespace azurerender
