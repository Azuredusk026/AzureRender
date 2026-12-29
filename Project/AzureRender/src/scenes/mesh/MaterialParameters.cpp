#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "scenes/mesh/ReflectionResources.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "assets/UnlitTextureLayers.hpp"

#include <algorithm>

namespace azurerender {

void OpaqueAndTransparentFeature::prepareMaterialParameters() {
    const auto& settings = *view_.settings;
    auto& uniform = view_.staticCamera;
    validateUnlitEffectFrame(settings.unlitEffects);
    uniform.surface.unlitGrade = {settings.unlitEffects.exposureGain, settings.unlitEffects.saturation, 0, 0};
    uniform.surface.unlitColorGain = {settings.unlitEffects.colorGain[0], settings.unlitEffects.colorGain[1],
                                      settings.unlitEffects.colorGain[2], 0};
    uniform.surface.renderingParameters = {
        settings.outline.silhouetteWidthPixels * (settings.antiAliasing == 2 ? 2.F : 1.F),
        settings.stylizedLightingEnabled ? settings.styleMaskStrength : 0.0F,
        settings.stylizedLightingEnabled ? settings.diffuseBandThreshold : -1.0F,
        mainShadowKernelParameter(settings.shadow.resolve(shadows_.filter),
                                  settings.shadow.maximumFilterRadiusTexels),
    };
    constexpr std::array<std::array<float, 4>, 5> kShowcasePresets = {{
        {0.0F, 1.08F, 0.24F, 0.18F},
        {1.0F, 1.08F, 0.26F, 0.10F},
        {2.0F, 0.95F, 0.08F, 0.05F},
        {3.0F, 0.48F, 0.04F, 0.85F},
        {4.0F, 0.18F, 0.02F, 0.08F},
    }};
    uniform.surface.showcaseParameters =
        kShowcasePresets[std::min<std::size_t>(settings.showcasePreset, kShowcasePresets.size() - 1)];
    uniform.surface.qaParameters = {
        static_cast<float>(view_.qaIsolationMode),
        static_cast<float>(view_.qaEffectMode),
        view_.qaEffectEnabled ? 1.0F : 0.0F,
        view_.qaHarnessEnabled ? 1.0F : 0.0F,
    };
    uniform.face.faceLightDirection = {0, 0, -1, 0};
    uniform.face.faceSdfParameters = {
        inventory_.faceSdfPrepared && settings.faceSdf.enabled ? 1.0F : 0.0F,
        settings.faceSdf.threshold,
        settings.faceSdf.softness,
        settings.faceSdf.mirrorHorizontal ? 1.0F : 0.0F,
    };
    uniform.face.faceSdfShadowColor = settings.faceSdf.shadowColor;
    surface_.singlePassOpaqueActive =
        surface_.singlePassOpaquePrepared && bindings_.graphics.view().resolve != VK_NULL_HANDLE &&
        settings.sceneLightingEnabled && !surface_.referenceCamera && !view_.gizmoActive &&
        view_.selectedPrimitiveIndex < 0 && view_.qaIsolationMode == 0 && view_.qaEffectMode == 0 &&
        (!reflection_.shadingActive[view_.currentFrame] || reflection_.active[view_.currentFrame]);
    surface_.opaqueRadianceActive =
        !surface_.singlePassOpaqueActive && surface_.opaqueRadiance && reflection_.active[view_.currentFrame] &&
        !surface_.referenceCamera && !view_.gizmoActive && view_.qaIsolationMode == 0 && view_.qaEffectMode == 0 &&
        std::any_of(bindings_.sampling.opaqueRadiance().begin(), bindings_.sampling.opaqueRadiance().end(),
                    [](VkPipeline p) { return p != VK_NULL_HANDLE; });
}

} // namespace azurerender
