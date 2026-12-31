#include "app/MainViewCamera.hpp"

#include "app/QaProfile.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/ViewClipRange.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/camera/GameCameraService.hpp"

namespace azurerender {
MainViewCamera MainViewCamera::capture(const GameCameraSelection& selected, RuntimeLifecycle& runtime) {
    MainViewCamera result{selected.view};
    if (selected.view && !selected.node.empty()) {
        const auto entity = runtime.entity(selected.node);
        if (runtime.world().valid(entity)) {
            if (const auto* output = runtime.world().tryGet<azurerender::game::CameraOutput>(entity))
                result.volumeMask = output->volumeMask;
        }
    }
    return result;
}

RenderCamera MainViewCamera::resolve(RenderSettings& settings, const Input& input) const {
    CameraViewDescriptor fallback;
    fallback.position = input.position;
    fallback.target = input.target;
    fallback.nearPlane = settings.cameraNear;
    fallback.farPlane = settings.cameraFar;
    auto source = game;
    if (input.pose) {
        source = input.pose;
        source->nearPlane = game ? game->nearPlane : fallback.nearPlane;
        source->farPlane = game ? game->farPlane : fallback.farPlane;
    }
    const auto editor = input.editing ? settings.cameraView : std::nullopt;
    auto camera = selectRenderCamera(editor, source, fallback);
    const auto& view = camera.view;
    if (input.renderer && (view.projectionOffsetX != 0 || view.projectionOffsetY != 0 || view.referenceCalibration))
        validateSceneRendererCamera(input.renderer->capabilities(), view);
    const auto range = ViewClipRange::fit(view, settings.shadowDistance, settings.shadow);
    // A pose override on the selected game lens keeps its layers. An editor
    // view or a fallback has no dependency on the game camera's output.
    const bool usesGame = game && (camera.source == RenderCameraSource::GameCamera ||
                                    camera.source == RenderCameraSource::Diagnostic);
    if (input.world)
        ecs::applyActivePostProcessVolume(*input.world, settings, input.seconds, input.scatter,
                                         view.position, runtimeComponentRegistry().volumeRules(),
                                         usesGame ? volumeMask : UINT32_MAX);
    input.profile.applyFrame(settings);
    range.apply(settings);
    if (input.profile.showcase && camera.source == RenderCameraSource::Fallback)
        settings.cameraView.reset(); // The showcase lens scales the projection after construction.
    else
        settings.cameraView = view;
    return camera;
}
} // namespace azurerender
