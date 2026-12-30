#pragma once
#include "render/CameraViewDescriptor.hpp"
namespace azurerender {
enum class RenderCameraSource { SceneView, GameCamera, Fallback, Diagnostic };
struct RenderCamera {
    CameraViewDescriptor view;
    RenderCameraSource source=RenderCameraSource::Fallback;
};
}
