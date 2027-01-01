#pragma once

#include "editor/viewport/EditorViewDescriptor.hpp"
#include <optional>

namespace azurerender {
// Each scene tab remembers its initial host camera, including orthographic projects.
struct SceneViewHome {
    std::optional<EditorViewDescriptor> initial;
};
} // namespace azurerender
