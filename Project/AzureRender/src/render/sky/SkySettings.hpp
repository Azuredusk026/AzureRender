#pragma once
#include "render/sky/WorldEnvironment.hpp"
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
    WorldEnvironment world;

    // Studio lighting follows intensity even when the camera sees a solid color.
    bool worldBackground() const { return mode == SkyMode::Environment && world.authored(); }
    float backgroundGain() const {
        if (worldBackground()) return std::exp2(world.backgroundExposure);
        return world.selected() ? 1.F : intensity;
    }
    const SkyMaterial* activeMaterial() const { return worldBackground() ? nullptr : material.get(); }
};

} // namespace azurerender
