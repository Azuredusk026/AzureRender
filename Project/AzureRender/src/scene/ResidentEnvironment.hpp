#pragma once

#include <array>

namespace azurerender::scene {

// Projection-only metadata. A resident lighting table shares one prefiltered
// fallback at unit gain. Frame settings supply the selected sky intensity.
struct ResidentEnvironment {
    static constexpr const char* kTypeId = "azure.resident-environment";
    std::array<float, 3> color{.12F, .20F, .34F};
};

} // namespace azurerender::scene
