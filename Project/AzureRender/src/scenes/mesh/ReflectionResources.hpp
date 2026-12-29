#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/PlanarReflectionGpu.hpp"
#include "render/PlanarReflectionView.hpp"
#include "render/ProjectedScreenReflectionGpu.hpp"
#include "render/ReflectionReprojection.hpp"
#include "render/ScreenReflectionGpu.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"

namespace azurerender::mesh {

struct ReflectionResources {
    std::unique_ptr<PlanarReflectionGpu> planar;
    std::optional<std::size_t> planarIndex;
    PlanarSourceSelection planarSources;
    std::optional<PlanarReflectionView> planarView;
    std::unique_ptr<ScreenReflectionGpu> screenReflections;
    std::unique_ptr<ProjectedScreenReflectionGpu> projectedReflections;
    ScreenSpaceReflectionAlgorithm algorithmRequest = ScreenSpaceReflectionAlgorithm::Linear;
    std::string fallbackReason;
    std::unique_ptr<ReflectionReprojectionGpu> reprojection;
    bool projectedReflectionHistoryPrepared = false;
    std::unique_ptr<MotionVectorTarget> ownedMotion;
    SceneMotionPass motion;
    std::array<VkFramebuffer, kMaxFramesInFlight> motionFramebuffers{};
    std::array<GpuTexture, kMaxFramesInFlight> projectedHistoryLayer{};
    std::array<VkFramebuffer, kMaxFramesInFlight> projectedHistoryLayerFrames{};
    VkRenderPass projectedHistoryLayerPass{};
    std::array<bool, kMaxFramesInFlight> historyValid{};
    std::optional<unsigned> pendingSlot;
    std::optional<ReflectionTraceView> pendingView;
    ReflectionTraceView historyView{};
    std::array<float, 2> pendingJitterUv{}, historyJitterUv{};
    std::array<std::array<float, 2>, kMaxFramesInFlight> motionUvOffsets{};
    std::array<std::uint64_t, kMaxFramesInFlight> inputSubmissions{};
    std::uint64_t historySubmission = 0;
    unsigned historySlot = 0;
    std::string historyPreparation;
    rhi::GpuImage fallback{};
    VkImageView fallbackView{};
    std::string preparation;
    std::array<bool, kMaxFramesInFlight> descriptorPublished{}, active{}, shadingActive{};
    std::array<ReflectionTraceView, kMaxFramesInFlight> views{};
    std::array<ScreenSpaceReflectionSettings, kMaxFramesInFlight> settings{};
    VkFormat surfaceFormat = VK_FORMAT_R32_SFLOAT;
};

} // namespace azurerender::mesh
