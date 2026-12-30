#pragma once
#include "editor/EditorRenderResourceState.hpp"
#include "render/RenderContext.hpp"
#include "render/EnvironmentAsset.hpp"
#include "extensions/ISceneRenderer.hpp"
#include <chrono>
#include <future>
#include <string>

namespace azurerender {
// The worker owns only a path and its decoded pixels. No renderer or
// editor object can outlive its owner through this request.
struct EditorStudioLightRequest {
    std::string path;
    std::future<EnvironmentImage> decoded;
    std::chrono::steady_clock::time_point started;
};
struct EditorSceneReload {
    azurerender::RenderSettings settings;
    azurerender::RenderContext context;
    azurerender::EditorRenderResourceState resources;
    std::unique_ptr<azurerender::ISceneRenderer> renderer;
};
}
