#include "render/scene_passes/SceneSurfaceDemand.hpp"
#include "render/MaterialPipelinePolicy.hpp"

#include <algorithm>

namespace azurerender {

void SceneSurfaceDemand::include(const LoadedAsset& asset) {
    for (const auto& material : asset.materials) {
        const auto& layers = material.unlitTextureLayers;
        const bool color = layers.useVertexColor && !asset.vertexColors.empty();
        const bool add = layers.present && layers.composite == UnlitTextureLayers::Composite::Additive;
        const bool inclusive = layers.depthCompare == UnlitTextureLayers::DepthCompare::LessOrEqual;
        displayMask |= material.displayTransform != MaterialDisplayTransform::Scene;
        projectedSurface |= material.outlineSurface.present && material.outlineSurface.projectSurface;
        additive |= add;
        vertexColorAdditive |= add && color;
        multiply |= (material.materialFeatures & MaterialFeatureMultiplyComposite) != 0;
        multiplyDepth |= material.multiplyDepthPrepass;
        sceneTint |= (material.materialFeatures & MaterialFeatureSceneTint) != 0;
        if (projectedHistoryOverlay(material)) history.emplace(inclusive, color);
        overlays.include(material, color);

        // Keep one excess key so a stencil-capable target can diagnose an overflow.
        const auto& state = material.materialStencil;
        if (state.enabled && stencils.size() <= maxStencilVariants) {
            const auto same = [&](const Stencil& entry) {
                return entry.state == state && entry.additive == add && entry.vertexColor == color;
            };
            if (std::none_of(stencils.begin(), stencils.end(), same))
                stencils.push_back({state, add, color});
        }
        if (material.alphaMode != AssetAlphaMode::Blend) continue;
        earlyReadOnly |= earlyReadOnlyBlendMaterial(material);
        earlyLit |= earlyLitReadOnlyBlendMaterial(material);
        if (earlyUnlitBlendMaterial(material)) earlyUnlit.emplace(add, inclusive, color);
        if (earlyRefractionMaterial(material)) refraction[material.doubleSided] = true;

        const auto type = static_cast<std::uint32_t>(material.materialClass);
        if (!blendClass) blendClass = type;
        else if (*blendClass != type) blendClass = UINT32_MAX;
        blendIntersection &= material.materialFeatures;
        blendUnion |= material.materialFeatures;
        // Hair integrals use ordinary blend as their multisample fallback.
        blend |= !color || (material.materialFeatures & MaterialFeatureHairPixelIntegral) != 0;
        vertexColorBlend |= color;
    }
}

} // namespace azurerender
