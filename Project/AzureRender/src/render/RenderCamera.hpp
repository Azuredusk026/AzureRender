#pragma once
#include "render/CameraProjection.hpp"
namespace azurerender {
enum class RenderCameraSource { SceneView, GameCamera, Fallback, Diagnostic };
struct RenderCamera {
    CameraViewDescriptor view;
    RenderCameraSource source=RenderCameraSource::Fallback;
};
}
