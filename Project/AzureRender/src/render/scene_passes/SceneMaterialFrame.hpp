#pragma once
#include "assets/GltfLoader.hpp"
#include "render/MaterialSampling.hpp"

namespace azurerender {
struct SceneMaterialFrame {
    bool temporalSamples;
    bool alphaCoverage;

    std::uint32_t features(const AssetMaterial& material) const noexcept {
        constexpr auto customCoverage = MaterialFeatureOverlay | MaterialFeatureSceneTint |
                                        MaterialFeatureSceneRefraction | MaterialFeatureMultiplyComposite |
                                        MaterialFeatureEyeRadialSurface;
        const bool temporalCoverage =
            (material.alphaMode == AssetAlphaMode::Blend || material.alphaMode == AssetAlphaMode::Mask) &&
            material.materialClass != AssetMaterialClass::Overlay &&
            (material.materialFeatures & customCoverage) == 0 && alphaCoverage;
        return materialSamplingFeatures(material.materialFeatures,
                                        temporalSamples && material.alphaMode != AssetAlphaMode::Blend &&
                                            material.materialClass != AssetMaterialClass::Overlay,
                                        temporalCoverage);
    }
};
} // namespace azurerender
