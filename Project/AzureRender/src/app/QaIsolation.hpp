#pragma once

#include <cstdint>
#include <string_view>

namespace azurerender {

struct QaIsolationView {
    std::string_view name;
    std::uint32_t shaderMode;
    std::uint32_t postProcessView;
    bool supportsExposure;
    bool excludeViewFog = false;
    bool preGradeComposite = false;
};

// Numeric modes are shared with mesh.frag and the post-processing shaders.
inline constexpr QaIsolationView kQaIsolationViews[] = {
    {"beauty", 0, 0, false},
    {"pre-grade", 0, 0, true, false, true},
    {"albedo", 1, 0, true},
    {"world-normal", 0, 1, false},
    {"depth", 0, 4, false},
    {"diffuse-band", 2, 0, false},
    {"shadow-visibility", 3, 0, false},
    {"hair-kk", 4, 0, true},
    {"rim", 5, 0, true},
    {"specular", 6, 0, true},
    {"emissive", 7, 0, true},
    {"outline", 0, 2, false},
    {"shadow-map", 0, 3, false},
    {"material-id", 8, 0, false},
    {"style-mask", 9, 0, false},
    {"ambient", 10, 0, true},
    {"direct-diffuse", 11, 0, true},
    {"shadow-tint", 12, 0, false},
    {"face-sdf", 13, 0, false},
    {"overlay", 14, 0, true},
    {"bloom", 15, 0, false},
    {"brow-mask", 16, 0, false},
    {"roughness", 17, 0, false},
    {"metallic", 18, 0, false},
    {"direct-specular", 19, 0, true},
    {"reflection", 20, 0, true},
    {"shaded-normal", 21, 0, false},
    {"shadow-color", 22, 0, false},
    {"object-shadow-visibility", 23, 0, false},
    {"ao", 24, 0, false, true},
    {"indirect-irradiance", 25, 0, true, true},
};

inline constexpr const QaIsolationView* findQaIsolation(std::string_view name) {
    for (const auto& view : kQaIsolationViews)
        if (view.name == name) return &view;
    return nullptr;
}

} // namespace azurerender
