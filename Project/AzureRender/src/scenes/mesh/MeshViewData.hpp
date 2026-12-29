#pragma once

#include "scenes/mesh/MeshShaderData.hpp"
#include "render/RenderSettings.hpp"
#include "render/SceneRendererCapabilities.hpp"
#include "render/ScenePlaybackSnapshot.hpp"
#include "render/RenderMath.hpp"
#include "scene/SceneTransformCache.hpp"

namespace azurerender::mesh {

struct MeshViewData {
    VkSampleCountFlagBits rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    const RenderSettings* settings = nullptr;
    RenderSettings frameSettings;
    UniformBufferObject staticCamera{};
    std::array<float, 2> samplingJitter{};
    std::uint64_t temporalSceneGeneration = 1;
    scene::SceneDescription scene;
    scene::SceneTransformCache transforms;
    bool worldCoordinates = false;
    std::size_t currentFrame = 0;
    ScenePlaybackSnapshot playback;
    std::array<float, 3> cameraPosition{0.0F, 0.0F, 0.0F};
    std::array<float, 3> cameraTarget{0.0F, 0.0F, 0.0F};
    float rotationAngle = 0.0F;
    std::int32_t selectedPrimitiveIndex = -1;
    std::array<float, 3> gizmoTranslation{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gizmoRotation{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gizmoScale{1.0F, 1.0F, 1.0F};
    bool gizmoActive = false;
    std::uint32_t qaIsolationMode = 0;
    std::uint32_t qaEffectMode = 0;
    bool qaEffectEnabled = true;
    bool qaHarnessEnabled = false;
    std::array<float, 16> currentModel{};
    // Frame camera and light matrices, kept so rebuildSceneInstances can
    // compose per-instance matrices with identical operation order.
    std::array<float, 16> viewMatrix{};
    std::array<float, 16> projectionMatrix{};
    std::array<float, 16> samplingProjectionMatrix{};
    // Bind-pose contact pivot estimated from the lowest character vertices.
    // X/Z define both the turntable axis and showcase-platform centre.
    std::array<float, 3> footPivot{0.0F, 0.0F, 0.0F};
    internal::Vector3 frameCharacterLight{0, 1, 0};
    std::uint64_t cachedSceneLayoutGeneration = 0;
    RendererSceneState state;
};

} // namespace azurerender::mesh
