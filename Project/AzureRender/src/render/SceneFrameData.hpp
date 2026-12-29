#pragma once

#include "animation/AnimationClipSample.hpp"
#include "animation/MaskedAnimation.hpp"
#include "render/RenderCamera.hpp"
#include "render/ScenePlaybackSnapshot.hpp"
#include "scene/SceneDescription.hpp"

#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct AssetPose;
struct ExpressionPose;

namespace azurerender {
namespace scene { struct SurfaceContacts; }
struct RenderSettings;

// Per-frame state the engine hands to every scene renderer. Scene-specific
// simulation state (camera, animation, QA flags) is forwarded here so the
// engine stays the single owner of host-level input while the renderer owns
// the scene rendering itself.
struct NodeAnimationFrame {
    std::string node;
    std::uint32_t clip = 0;
    double time = 0;
    bool loop = true;
    std::uint32_t previousClip = 0;
    double previousTime = 0;
    float blend = 1;
    bool previousLoop = true;
    std::array<float, 2> morph{};
    std::vector<float> morphOverrides;
    std::shared_ptr<const ExpressionPose> expression;
    float expressionWeight=1;
    std::vector<AnimationClipSample> samples;
    std::vector<AnimationClipLayerFrame> clipLayers;
    // Immutable sampled local pose, before expressions and procedural bone layers.
    std::shared_ptr<const AssetPose> inertialPose;
    std::shared_ptr<const scene::SurfaceContacts> surfaceContacts;
};
struct SceneFrameData {
    float deltaSeconds = 0.0F;
    double timeSeconds = 0.0;
    std::optional<double> simulationPresentationSeconds;

    const RenderSettings* renderSettings = nullptr;
    std::shared_ptr<const scene::SceneDescription> sceneSnapshot;
    std::vector<NodeAnimationFrame> animations;
    ScenePlaybackSnapshot playback;

    float cameraPosition[3]{0.0F, 0.0F, 0.0F};
    float cameraTarget[3]{0.0F, 0.0F, 0.0F};
    bool cameraOverride=false;
    RenderCamera camera;
    std::string fadingTarget;
    float targetOpacity = 1;
    float rotationAngle = 0.0F;

    std::uint32_t qaIsolationMode = 0;
    std::uint32_t qaEffectMode = 0;
    bool qaEffectEnabled = true;
    bool qaHarnessEnabled = false;
    bool qaLightScan = false;

    std::uint64_t capturedFrames = 0;
    std::uint32_t captureFps = 60;
    bool captureActive = false;
    bool technicalSequence = false;
    std::uint32_t technicalSequenceChapter =
        std::numeric_limits<std::uint32_t>::max();
    std::uint32_t currentFrame = 0;

    // Editor interaction state the engine forwards for highlight/gizmo use.
    std::int32_t selectedPrimitiveIndex = -1;
    float gizmoTranslation[3]{0.0F, 0.0F, 0.0F};
    float gizmoRotation[3]{0.0F, 0.0F, 0.0F};
    float gizmoScale[3]{1.0F, 1.0F, 1.0F};
    bool gizmoActive = false;

    std::uint32_t swapchainWidth = 0;
    std::uint32_t swapchainHeight = 0;

    // The output view defines the lens. Shading and depth addressing use the raster above.
    VkExtent2D projectionExtent{};

    // Startup resource policy. Independent of dynamic resolution and camera jitter.
    std::uint32_t skyDetailTier = 2;

    [[nodiscard]] float projectionAspect() const noexcept {
        if (projectionExtent.width && projectionExtent.height)
            return static_cast<float>(projectionExtent.width) / static_cast<float>(projectionExtent.height);
        return static_cast<float>(swapchainWidth) / static_cast<float>(swapchainHeight ? swapchainHeight : 1U);
    }
};
} // namespace azurerender
