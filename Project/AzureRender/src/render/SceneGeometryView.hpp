#pragma once

#include "render/RenderContext.hpp"
#include "render/RenderGraphBlackboard.hpp"

namespace azurerender {

// Borrowed for synchronous pass declaration only. Consumers must bake or
// copy what they need before recording; the scene owns assets and poses.
struct SceneGeometryView {
    const std::vector<RendererSceneState::Pickable>& instances;
};
inline constexpr RenderGraphKey<SceneGeometryView> sceneGeometryView{"scene.geometry-instances"};

} // namespace azurerender
