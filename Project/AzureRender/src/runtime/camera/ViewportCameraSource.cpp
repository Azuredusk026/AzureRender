#include "runtime/camera/CameraRegistry.hpp"
#include "render/CameraViewValidation.hpp"
#include <utility>

namespace azurerender {

void ViewportCameraSource::collect(const Submit& submit) const {
    const auto emit = [&](const char* id, RenderCameraSource source, const auto& view) {
        if (!view) return;
        CameraRenderRequest request;
        request.cameraId = id;
        request.camera = {*view, source};
        submit(std::move(request));
    };
    emit("@viewport/editor", RenderCameraSource::SceneView, editor);
    emit("@viewport/qa", RenderCameraSource::Diagnostic, diagnostic);
    emit("@viewport/game", RenderCameraSource::GameCamera, game);
    emit("@viewport/fallback", RenderCameraSource::Fallback, fallback);
}

RenderCamera selectRenderCamera(const std::optional<CameraViewDescriptor>& sceneView,
                                const std::optional<CameraViewDescriptor>& gameView,
                                const CameraViewDescriptor& fallback) {
    ViewportCameraSource source;
    source.editor = sceneView;
    if (gameView && gameView->intent == CameraViewIntent::ExplicitOverride) source.diagnostic = gameView;
    else source.game = gameView;
    source.fallback = fallback;
    CameraRegistry cameras;
    cameras.registerSource(source);
    const auto& camera = cameras.primary()->camera; // fallback always registered
    validateCameraView(camera.view, 1.F);
    return camera;
}
} // namespace azurerender
