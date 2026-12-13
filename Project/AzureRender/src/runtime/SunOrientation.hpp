#pragma once
#include "scene/EnvironmentComponents.hpp"
#include "scene/RenderComponentSet.hpp"
#include <cmath>
#include <memory>
#include <stdexcept>

namespace azurerender {
// Opt in to the node's world-space -Z axis. Standalone atmospheres keep
// their authored world-space sun direction even when a parent rotates.
struct SunOrientation {
    static constexpr const char* kTypeId = "azure.sun-orientation";
    bool enabled = true;
};

inline bool tracksSun(const std::shared_ptr<const scene::RenderComponentSet>& fields) {
    if (!fields) return false;
    const auto* track = fields->get<SunOrientation>();
    const auto* air = fields->get<AtmosphereComponent>();
    return track && track->enabled && air && air->enabled;
}

inline auto orientedAtmosphere(const scene::RenderComponentSet& source,
                               const std::array<float,16>& world) {
    auto fields = std::make_shared<scene::RenderComponentSet>(source);
    auto& air = std::any_cast<AtmosphereComponent&>(fields->values.at(AtmosphereComponent::kTypeId));
    const float length = std::hypot(world[8],world[9],world[10]);
    if (!(length>1e-6F)) throw std::runtime_error("Degenerate solar axis");
    for (unsigned i=0;i<3;++i) air.sunDirection[i]=-world[8+i]/length;
    if (fields->envelopes.contains(AtmosphereComponent::kTypeId))
        fields->envelopes[AtmosphereComponent::kTypeId]["data"]["sunDirection"]=air.sunDirection;
    return fields;
}

inline void applySunDirection(const std::shared_ptr<const scene::RenderComponentSet>& fields,
                              std::array<float,3>& direction) {
    if (!fields) return;
    const auto* air=fields->get<AtmosphereComponent>();
    if (air && air->enabled && air->driveDirectionalLight)
        for (unsigned i=0;i<3;++i) direction[i]=-air->sunDirection[i];
}
}
