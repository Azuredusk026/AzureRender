#pragma once

#include "assets/GltfLoader.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender {
// Both controls occupy the same two rows only on lit, mutually exclusive
// classes. Never reinterpret the unlit layer distortion or emission fields.
inline void validateMaterialNprDetail(const AssetMaterial& m) {
    if (!m.angelRing && !m.softShadow) return;
    constexpr auto incompatible = MaterialFeatureUnlitSurface | MaterialFeatureMultiplyComposite
        | MaterialFeatureOverlay | MaterialFeatureUnlitTextureLayers | MaterialFeatureSceneRefraction;
    if (m.materialProfileVersion != 2 || m.unlitTextureLayers.present || (m.materialFeatures & incompatible))
        throw std::invalid_argument("angelRing and softShadow require a lit version-two material");
    const auto range = [](float f, float lo, float hi) { return std::isfinite(f) && f >= lo && f <= hi; };
    if (m.angelRing) {
        const auto& p = *m.angelRing;
        if (m.materialClass != AssetMaterialClass::Hair || !(m.materialFeatures & MaterialFeatureHairAnisotropy)
            || !range(p.strength,0,4) || !range(p.width,.01F,1) || !range(p.elevation,-1,1)
            || !range(p.anisotropy,0,1)
            || !std::all_of(p.color.begin(),p.color.end(),[&](float c){return range(c,0,4);}))
            throw std::invalid_argument("Invalid angelRing parameters or missing hair anisotropy");
    }
    if (m.softShadow) {
        const auto& p = *m.softShadow;
        const bool supports = m.materialClass == AssetMaterialClass::Skin || m.materialClass == AssetMaterialClass::Face
            || m.materialClass == AssetMaterialClass::Fabric;
        if (!supports || !(m.materialFeatures & MaterialFeatureStylizedShadow)
            || !range(p.strength,0,1) || !range(p.width,.01F,1) || !range(p.threshold,-1,1)
            || !range(p.occlusion,0,1)
            || !std::all_of(p.color.begin(),p.color.end(),[&](float c){return range(c,0,1);}))
            throw std::invalid_argument("Invalid softShadow parameters or missing stylized shadow receiver");
    }
}
} // namespace azurerender
