#pragma once
#include "editor/EditorRenderResourceState.hpp"
#include "render/RenderContext.hpp"
#include "extensions/ISceneRenderer.hpp"

namespace azurerender {
struct EditorSceneReload {
    azurerender::RenderSettings settings;
    azurerender::RenderContext context;
    azurerender::EditorRenderResourceState resources;
    std::unique_ptr<azurerender::ISceneRenderer> renderer;
};
}
