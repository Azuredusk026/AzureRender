#pragma once
#include "render/reload/RenderReloadOptions.hpp"

#include "render/EnvironmentAsset.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "scene/SceneDescription.hpp"

#include <vulkan/vulkan.h>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

struct LoadedAsset;

namespace azurerender {
namespace rhi { struct RenderPassDesc; }
struct RendererProfile;
struct FeatureCameraStack;
class SceneViewPreparation;
class MotionVectorTarget;
struct ScreenObjectVisibilityNumerics;
struct SceneSampleAttachments;

// Replaced after the view's submissions retire. Initialization-only inputs
// (preparedMeshes and sceneViewPreparation) expire when synchronous loading returns.
struct RenderViewContext {
    const std::map<std::string, std::shared_ptr<const LoadedAsset>>* preparedMeshes = nullptr;
    SceneViewPreparation* sceneViewPreparation = nullptr;
    bool backgroundPipelinePreparation = ReloadPreparationScope::active();
    scene::SceneDescription scene;
    bool sceneWorldCoordinates = false;
    SceneEnvironmentSource environment;
    std::string shaderDirectory;
    std::string rampAtlasPath;

    VkExtent2D renderExtent{};
    VkExtent2D swapchainExtent{};
    VkFormat sceneColorFormat = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat normalFormat = VK_FORMAT_R8G8B8A8_UNORM;
    bool displayMaskEnabled = false;
    VkSampleCountFlagBits rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    bool msaaSharedLighting = false;
    VkRenderPass sceneRenderPass = VK_NULL_HANDLE;
    std::shared_ptr<const rhi::RenderPassDesc> scenePassDescription;
    std::weak_ptr<SceneSampleAttachments> snapshotAttachments;
    MotionVectorTarget* motionOutput = nullptr;

    VkFormat shadowFormat = VK_FORMAT_UNDEFINED;
    VkRenderPass shadowRenderPass = VK_NULL_HANDLE;
    VkFramebuffer shadowFramebuffer = VK_NULL_HANDLE;
    VkImageView shadowImageView = VK_NULL_HANDLE;
    VkImage shadowImage = VK_NULL_HANDLE;
    VkSampler shadowSampler = VK_NULL_HANDLE;
    std::uint32_t shadowMapSize = 2048;
    std::uint32_t shadowCascadeCount = 4;
    bool compactObjectShadows = false;
    MainLightShadowFilter mainLightShadowFilter = MainLightShadowFilter::ContactHardening;

    bool computeSkinning = false;
    bool gpuCulling = false;
    bool visibilityPrototype = false;
    bool cullingEnabled = true;
    bool faceCullingEnabled = true;
    bool depthTestEnabled = true;
    std::uint32_t qaInstanceCount = 1;
    bool referenceCameraPrograms = false;
    bool referenceSceneDepthPrograms = false;
    bool referenceSceneVisibilityPrograms = false;
    bool referenceSceneObjectVisibilityPrograms = false;
    std::shared_ptr<const ScreenObjectVisibilityNumerics> referenceObjectVisibilityNumerics;

    // Borrowed until view closure. A null profile uses the scene default.
    const RendererProfile* rendererProfile = nullptr;
    void (*resolveFeatureCameras)(FeatureCameraStack&) = nullptr;
};

inline std::uint32_t sceneColorAttachmentCount(const RenderViewContext& view) noexcept {
    return view.displayMaskEnabled ? 3U : 2U;
}

inline VkClearValue sceneDisplayMaskClearValue() noexcept {
    VkClearValue value{};
    value.color.float32[0] = 1;
    return value;
}
} // namespace azurerender
