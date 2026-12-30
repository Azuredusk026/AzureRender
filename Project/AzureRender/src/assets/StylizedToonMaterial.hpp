#pragma once

#include "assets/GltfLoader.hpp"
#include "assets/StylizedToon.hpp"
#include <cmath>
#include <stdexcept>

namespace azurerender {

inline StylizedToon::Color toonLinearColor(StylizedToon::Color color) {
    for (unsigned i = 0; i < 3; ++i) {
        const float c = color[i];
        if (c > 1.F) color[i] = std::pow(c, 2.2F);
        else color[i] = c <= .04045F ? c / 12.92F : std::pow((c + .055F) / 1.055F, 2.4F);
    }
    return color;
}

inline void validateToonSurface(const AssetMaterial& m) {
    if (!m.stylizedToon) return;
    const auto& t = *m.stylizedToon;
    if (!(t.shadowMainStrength >= 0 && t.shadowMainStrength <= 1))
        throw std::invalid_argument(m.name + " stylizedToon invalid shadowMainStrength");
    if (t.aaStrength && !(*t.aaStrength >= 0 && *t.aaStrength <= 1))
        throw std::invalid_argument(m.name + " stylizedToon invalid aaStrength");
    for (const auto value : {t.backfaceForceShadow, t.matcapEnableLighting, t.matcapMainStrength})
        if (!(value >= 0 && value <= 1))
            throw std::invalid_argument(m.name + " stylizedToon invalid shading response");
    if (static_cast<unsigned>(t.matcapBlendMode) > static_cast<unsigned>(StylizedToon::Blend::Multiply))
        throw std::invalid_argument(m.name + " stylizedToon invalid MatCap mode");
    if (m.lightmap && t.probeAnchor)
        throw std::invalid_argument(m.name + " azureProbeAnchor conflicts with a baked lightmap");
    constexpr auto allowed = MaterialFeatureSilhouetteOutline | MaterialFeatureShadowCoverageMask
        | MaterialFeatureEmissiveMask;
    if (m.materialProfileVersion != 2 || (m.materialFeatures & ~allowed)
        || m.angelRing || m.softShadow || m.eyeSurface.present || m.projectedHairRamp.present
        || m.coverageTexture.present || m.unlitTextureLayers.present || m.nprDiffuse.present
        || m.faceSdf.present || m.colorAdjustment.present || m.transmission > 0
        || m.materialClass == AssetMaterialClass::Overlay || m.alphaMode == AssetAlphaMode::Blend)
        throw std::invalid_argument(m.name + " stylizedToon requires exclusive opaque or masked shading");
    if (m.emissiveStrength > 0 && t.textures[1] >= 0)
        throw std::invalid_argument(m.name + " stylizedToon outlineTex conflicts with emission");
    if (t.emissionColorTrack && (!(m.emissiveStrength > 0) || !std::isfinite(m.emissiveStrength)))
        throw std::invalid_argument(m.name + " stylizedToon.emissionColorTrack requires positive emission");
    if (m.lightmap && (m.materialClass != AssetMaterialClass::Generic || m.alphaMode != AssetAlphaMode::Opaque
        || t.textures[2] >= 0 || m.styleMaskTexturePresent))
        throw std::invalid_argument(m.name + " stylizedToon lightmap requires opaque generic shading and a free rimShadeMask slot");
    if (!(t.lightMinLimit >= 0 && t.lightMinLimit <= t.lightMaxLimit && t.lightMaxLimit <= 16))
        throw std::invalid_argument(m.name + " stylizedToon invalid light limits");
    if ((t.outlineWidth > 0) != m.outlineSurface.present ||
        (t.outlineWidth > 0) != bool(m.materialFeatures & MaterialFeatureSilhouetteOutline))
        throw std::invalid_argument(m.name + " stylizedToon inconsistent outline width");
}

// A 24-bit integer is exactly representable in the profile's float lane.
// Mode 0..1, post-band AO 2 and three UNORM7 coefficients, low bit first.
// The shader decodes this word in azureToonResponse.
inline unsigned packToonResponse(const StylizedToon& toon) {
    const auto unit = [](float x) { return static_cast<unsigned>(x * 127.F + .5F); };
    return static_cast<unsigned>(toon.matcapBlendMode) | (toon.shadowPostAO ? 4U : 0U) |
           (unit(toon.matcapEnableLighting) << 3U) | (unit(toon.matcapMainStrength) << 10U) |
           (unit(toon.backfaceForceShadow) << 17U);
}

// Binding 27. The final three rows keep display, scale and normal routing common
// to all lit materials. Tag 2 uses probes, 3 + intensity uses the mesh's UV1 atlas.
inline void packToonRows(std::array<StylizedToon::Color, 23>& r, const AssetMaterial& m) {
    validateToonSurface(m);
    const StylizedToon& t = *m.stylizedToon;
    r[0] = toonLinearColor(t.shadow.color);
    r[1] = toonLinearColor(t.shadow2nd.color);
    r[2] = toonLinearColor(t.shadow3rd.color);
    r[3] = {t.shadow.border, t.shadow2nd.border, t.shadow3rd.border, t.shadowBorderRange};
    r[4] = {t.shadow.blur, t.shadow2nd.blur, t.shadow3rd.blur, static_cast<float>(packToonResponse(t))};
    r[5] = {t.shadow.receive, t.shadow2nd.receive, t.shadow3rd.receive, t.shadowStrength};
    r[6] = toonLinearColor(t.shadowBorderColor);
    // Store the border tint premultiplied so the fourth component is free.
    for (unsigned c = 0; c < 3; ++c) r[6][c] *= r[6][3];
    r[6][3] = t.rimShadeBlur;
    r[7] = {t.shadowMaskScale[0], t.shadowMaskScale[1], t.shadowMaskScale[2], t.shadowEnvStrength};
    r[8] = {t.shadowMaskBias[0], t.shadowMaskBias[1], t.shadowMaskBias[2], t.asUnlit};
    r[9] = toonLinearColor(t.rimColor);
    r[10] = toonLinearColor(t.rimIndirColor);
    r[11] = {t.rimDirRange, t.rimDirStrength, t.rimBorder, t.rimBlur};
    r[12] = {t.rimIndirRange, t.rimIndirBorder, t.rimIndirBlur, t.rimFresnelPower};
    r[13] = {t.rimEnableLighting, t.rimShadowMask, t.rimMainStrength, t.rimShadeFresnelPower};
    r[14] = toonLinearColor(t.backlightColor);
    r[15] = {t.backlightBorder, t.backlightBlur, t.backlightDirectivity, t.backlightReceiveShadow};
    r[16] = t.matcapEnabled.value_or(t.textures[3] >= 0) ? toonLinearColor(t.matcapColor)
                                                      : StylizedToon::Color{};
    r[17] = toonLinearColor(t.reflectionColor);
    r[18] = {t.specularBorder, t.specularBlur, t.smoothness, static_cast<float>(t.flags())};
    r[19] = {t.backlightMainStrength, t.backlightViewStrength, t.backlightNormalStrength, m.radianceScale};
    r[20] = toonLinearColor(t.rimShadeColor);
    r[21] = {static_cast<float>(m.displayTransform), t.lightMinLimit, t.lightMaxLimit, t.rimShadeBorder};
    r[22][1] = m.lightmap ? 3.F + m.lightmap->intensity : 2.F;
}
} // namespace azurerender
