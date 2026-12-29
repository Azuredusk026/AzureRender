#pragma once
#include "render/RenderCamera.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace azurerender {
// A frame-local target is owned by the declaring feature. Handles are
// nonzero and unique in the stack. The base view consumes all targets.
struct FeatureCameraTarget {
    std::string id;
    std::uint64_t handle = 0;
    RenderCamera camera;
    std::vector<std::string> dependencies;
};

struct FeatureCameraStack {
    RenderCamera base;
    std::vector<FeatureCameraTarget> targets;
};
} // namespace azurerender
