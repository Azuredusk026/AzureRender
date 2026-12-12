#pragma once
#include <cstdint>

namespace azurerender {
struct InertializationRequest {
    bool enabled = false;
    std::uint64_t generation = 0;
    double duration = 0;
};
}
