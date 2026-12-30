#pragma once
#include "app/EditorSceneReload.hpp"
#include "devtools/IShaderHotReloader.hpp"
#include "editor/EditorAutomation.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/preview/AssetThumbnailService.hpp"
#include "render/RenderViewService.hpp"

namespace azurerender {
struct EditorHostState {
    std::unique_ptr<IShaderHotReloader> shaderReloader;
    std::unique_ptr<RenderViewService> renderViews;
    std::unique_ptr<AssetThumbnailService> thumbnails;
    std::vector<RenderViewHandle> toolViews;
    std::uint64_t cameraPreview=0;
    std::string activeShaderDirectory,previewDiagnostic;
    std::uint64_t shaderReplacements=0;
    std::uint64_t previewDocumentRevision=0;
    nlohmann::json toolViewDescriptors,devtoolsReport=nlohmann::json::object();
    std::unique_ptr<ImGuiEditorLayer> editorLayer;
    std::array<float,3> savedEditorCamera{},savedEditorTarget{};
    bool editorWasPlaying=false;
    std::optional<std::uint32_t> frameSamplingPreview;
    float editorCameraNear=0,editorCameraFar=0;
    std::unique_ptr<EditorAutomation> editorAutomation;
    EditorRenderResourceState editorRenderResources;
    EditorRenderResourceState rejectedEditorResources;
    std::unique_ptr<EditorSceneReload> editorSceneReload;
    std::shared_ptr<const scene::SceneDescription> editorDisplayedScene;
    bool editorReloadQueued=false;
    std::optional<EditorStudioLightRequest> editorLightRequest;
    bool preservingEditorScene=false;
};
}
