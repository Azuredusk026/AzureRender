#pragma once

#include <cstdint>

namespace azurerender {
// All ranges in a batch share the index buffer, pipeline and descriptors.
struct FeatureIndexRange {
    std::uint32_t indexCount = 0, firstIndex = 0;
    std::uint32_t instanceCount = 1, firstInstance = 0;
};
} // namespace azurerender
