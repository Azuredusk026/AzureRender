#pragma once

#include <string>

namespace azurerender::scene {

// Empty target selects the owner. Additional controls may address different
// slots of the same renderer without duplicating its mesh or materials.
struct MaterialEmission {
    static constexpr const char* kTypeId = "azure.material-emission";
    static constexpr float kMaxGain = 32.F;
    std::string targetNode;
    std::string slot;
    float gain = 1.F;
    bool playColorTrack = false;
    // Presentation clock origin for the current instance or outfit.
    float trackStartSeconds = 0.F;
};
} // namespace azurerender::scene
