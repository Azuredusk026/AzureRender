#pragma once
#include "assets/GltfLoader.hpp"
#include "assets/StylizedToon.hpp"
#include "render/MaterialCutout.hpp"
#include "render/MaterialEmissionRuns.hpp"
#include "render/MaterialSampling.hpp"
#include "render/scene_passes/SceneEmission.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace azurerender {
// Matches the first 128 bytes of the mesh push range. Shadows use authored
// features directly. Camera passes apply the view's sampling policy below.
struct MaterialPushConstants {
    float alphaCutoff;
    std::uint32_t alphaMode;
    float emissiveStrength;
    float showcasePlatform;
    std::array<float, 4> aoColor;
    std::array<float, 4> lamShadowColor;
    std::array<float, 4> matcapColor;
    std::array<float, 4> hairParameters;
    std::array<float, 4> styleParameters;
    std::array<float, 4> featureParameters;
    std::uint32_t materialClass;
    std::uint32_t materialFeatures;
    std::uint32_t materialProfileVersion;
    std::uint32_t indexAndSelection;

    MaterialPushConstants(const AssetMaterial& m, std::size_t index) noexcept
        : emissiveStrength(m.emissiveStrength), showcasePlatform(m.showcasePlatform),
          aoColor(m.aoColor), lamShadowColor(m.lamShadowColor),
          matcapColor(m.materialClass == AssetMaterialClass::Hair ? m.hairViewParameters : m.matcapColor),
          hairParameters(m.hairParameters), styleParameters(m.styleParameters), featureParameters(m.featureParameters),
          materialClass(static_cast<std::uint32_t>(m.materialClass)), materialFeatures(m.materialFeatures),
          materialProfileVersion(m.materialProfileVersion), indexAndSelection(static_cast<std::uint32_t>(index << 1U)) {
        const auto cutout = MaterialCutout::of(m);
        alphaCutoff = cutout.parameter;
        alphaMode = cutout.mode;
        if (m.stylizedToon) {
            // RGB modulates emission. W carries independent lighting and coverage controls.
            styleParameters = {1.F, 1.F, 1.F, static_cast<float>(m.stylizedToon->lightingWord())};
        }
        if (m.unlitTextureLayers.present) {
            // Layered surfaces own these two otherwise unused push vectors.
            const auto& layers = m.unlitTextureLayers;
            styleParameters = {};
            if (layers.noiseBand) {
                const auto& band = *layers.noiseBand;
                styleParameters = {band.displacement, band.cellDensity, layers.clockRate, layers.clockOffsetSeconds};
                featureParameters = {band.phaseSpeeds[0], band.phaseSpeeds[1], band.phaseSpeeds[2],
                                     band.reflectZ ? -1.F : 1.F};
            }
        }
    }

    void applyEmission(const AssetMaterial& material, const MaterialEmissionValue& value) noexcept {
        emissiveStrength = material.emissiveStrength * value.gain;
        if (rendererEmission(material)) {
            const auto& tint = value.tint ? *value.tint : material.stylizedToon->emissionColorTrack->restColor();
            std::copy(tint.begin(), tint.end(), styleParameters.begin());
        }
    }

    void select() noexcept { indexAndSelection |= 1U; }
};
static_assert(std::is_standard_layout_v<MaterialPushConstants> && std::is_trivially_copyable_v<MaterialPushConstants>);
static_assert(sizeof(MaterialPushConstants) == 128);
static_assert(offsetof(MaterialPushConstants, hairParameters) == 64);
static_assert(offsetof(MaterialPushConstants, materialFeatures) == 116);
static_assert(offsetof(MaterialPushConstants, indexAndSelection) == 124);

struct SceneMaterialFrame {
    bool temporalSamples;
    bool alphaCoverage;
    SceneEmissionFrame emission{};
    std::array<float, 3> surfaceRadiance{};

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

    MaterialPushConstants push(const AssetMaterial& material, std::size_t index) const noexcept {
        MaterialPushConstants result(material, index);
        result.materialFeatures = features(material);
        if (const auto& env = material.environmentUnlit) {
            // The environment class owns both vectors. Zero local-light participation.
            const auto rgb = env->baseMultiplier(surfaceRadiance);
            result.styleParameters = {rgb[0], rgb[1], rgb[2], env->vertexColor ? 1.F : 0.F};
            result.featureParameters = {};
        }
        if (rendererEmission(material)) {
            result.applyEmission(material, {});
        } else if (material.stylizedToon && material.stylizedToon->emissionColorTrack) {
            const auto color = emission.at(index);
            std::copy(color.begin(), color.end(), result.styleParameters.begin());
        }
        return result;
    }
};
} // namespace azurerender
