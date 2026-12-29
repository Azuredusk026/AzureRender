#include "scenes/mesh/ReflectionFeature.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "render/ScreenSpaceReflection.hpp"

namespace azurerender {

void ReflectionFeature::prepareTrace() {
    const auto& settings = *view_.settings;
    auto& uniform = view_.staticCamera;
    const auto& reflection = settings.screenSpaceReflection;
    const bool reflectionActive =
        screenSpaceReflectionActive(reflection, settings.sceneLightingEnabled, view_.qaIsolationMode,
                                    !(view_.qaEffectMode == 5 && !view_.qaEffectEnabled));
    const bool reflectionComputed =
        reflection_.screenReflectionPrepared() && reflection.algorithm == reflection_.algorithmRequest &&
        (!reflection_.projectedReflections ||
         (view_.samplingProjectionMatrix[11] == -1 && view_.samplingProjectionMatrix[15] == 0 &&
          view_.samplingProjectionMatrix[10] < -1 && view_.samplingProjectionMatrix[14] < 0));
    uniform.ssr.screenReflectionTrace = {reflectionActive ? (reflectionComputed ? 2.F : 1.F) : 0.F,
                                         reflection.maxDistance, reflection.thickness, reflection.normalBias};
    uniform.ssr.screenReflectionQuality = {float(reflection.maxSteps), reflection.maxRoughness, reflection.edgeFade,
                                           reflection.strength};
    reflection_.shadingActive[view_.currentFrame] = reflectionActive;
    reflection_.active[view_.currentFrame] = reflectionActive && reflectionComputed;
    reflection_.settings[view_.currentFrame] = reflection;
    auto& traceView = reflection_.views[view_.currentFrame];
    traceView.projection = view_.samplingProjectionMatrix;
    traceView.worldToClip = uniform.view.worldToClip;
    for (unsigned axis = 0; axis < 3; ++axis) {
        traceView.position[axis] = uniform.view.cameraPosition[axis];
        traceView.right[axis] = uniform.view.cameraRight[axis];
        traceView.up[axis] = uniform.view.cameraUp[axis];
        traceView.forward[axis] = uniform.view.cameraForward[axis];
    }
}

} // namespace azurerender
