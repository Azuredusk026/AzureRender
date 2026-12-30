#pragma once
#include <array>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

namespace azurerender {
// Base and emission textures retain their glTF color space, UVs and factors.
// Only the base term is modulated by the surface directional light.
struct EnvironmentUnlit {
    float lightMix = 1.F;
    float normalizeLight = 1.F;
    float baseIntensity = 1.F;
    bool vertexColor = false;
    std::optional<float> ditherFade;

    // Constant across a primitive. Main and reflected views share the same response.
    std::array<float, 3> baseMultiplier(const std::array<float, 3>& radiance) const noexcept;
    static EnvironmentUnlit read(const nlohmann::json& profile, const std::string& alphaMode,
                                 const std::string& context);
};
} // namespace azurerender
