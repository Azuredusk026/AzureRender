#pragma once

#include <cstdint>

namespace azurerender::scene {

// A finite receiving surface in local XY. Its front side is local +Z.
// Width and height scale with the node. Other distances are in world units.
struct PlanarReflector {
    static constexpr const char* kTypeId="azure.planar-reflector";
    static constexpr std::uint32_t kVersion=1;
    bool enabled=false;
    bool markedOnly=false;
    float width=4, height=4;
    float resolutionScale=.5F;
    float clipBias=.01F;
    float receiverThickness=.03F;
    float normalThreshold=.9F;
    float maxRoughness=.6F;
    float strength=1.F;
    float filterRadius=3.F;
    float maxDistance=80.F;
};

// Unmarked opaque geometry still writes reflected depth. This lets a probe
// supply the baked building while a moving object can pass behind a pillar.
struct PlanarSource {
    static constexpr const char* kTypeId="azure.planar-source";
    static constexpr std::uint32_t kVersion=1;
    bool enabled=true;
};

} // namespace azurerender::scene
