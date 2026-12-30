#pragma once

#include <array>
#include <cmath>
#include <memory>
#include <string>

namespace azurerender {

// The renderer only sees the resolved payload. Catalog parsing, paths and
// translations belong to the host. Coefficients store irradiance divided by pi.
using WorldDiffuse = std::array<std::array<float, 3>, 9>;
struct WorldRadiance {
    std::string path;
    std::string fingerprint;
    WorldDiffuse diffuse{};
};

struct WorldEnvironment {
    static constexpr unsigned kSchemaVersion = 1;
    std::string studioLight;
    float backgroundExposure = 0.F;
    float backgroundBlur = 0.F;
    float backgroundOpacity = 1.F;
    std::shared_ptr<const WorldRadiance> radiance;

    bool selected() const noexcept { return !studioLight.empty(); }
    bool authored() const noexcept {
        return selected() || backgroundExposure != 0.F || backgroundBlur != 0.F || backgroundOpacity != 1.F;
    }
};

inline std::array<float, 3> worldDiffuse(const WorldDiffuse& sh, float x, float y, float z) {
    const float terms[] = {1.F, x, y, z, x*y, y*z, z*x, x*x-z*z, 3.F*y*y-1.F};
    std::array<float, 3> color{};
    for (unsigned i = 0; i < sh.size(); ++i)
        for (unsigned channel = 0; channel < color.size(); ++channel)
            color[channel] += sh[i][channel] * terms[i];
    for (auto& component : color) component = std::fmax(0.F, component);
    return color;
}

} // namespace azurerender
