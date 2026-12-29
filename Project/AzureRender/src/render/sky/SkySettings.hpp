#pragma once
#include <array>
#include <cstdint>
#include <memory>

namespace azurerender {
struct SkyMaterial;
enum class SkyMode : std::uint32_t { Procedural = 0, Environment = 1, Solid = 2 };
struct SkySettings {
    SkyMode mode = SkyMode::Procedural;
    std::array<float, 3> color{.035F, .045F, .065F};
    float intensity = 1.F;
    float rotationDegrees = 0.F;
    std::shared_ptr<const SkyMaterial> material;
};

} // namespace azurerender
