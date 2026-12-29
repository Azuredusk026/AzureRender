#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "render/ObjectShadowAtlas.hpp"
#include "render/ShadowHistoryCache.hpp"
#include "render/ShadowHistoryPolicy.hpp"
#include "render/ShadowTileBounds.hpp"

namespace azurerender::mesh {

struct ShadowHistoryCaster {
    scene::AxisAlignedBounds bounds{};
    bool dynamic = false;
};

struct ShadowResources {
    bool historyCapable = false, historyRecorded = false;
    std::unique_ptr<ShadowHistoryCache> history;
    std::array<rhi::GpuBuffer, kMaxFramesInFlight> historyInputs{};
    std::array<bool, kMaxFramesInFlight> historyStatisticsValid{};
    std::optional<ShadowHistoryCache::Ticket> historyClear;
    ShadowHistoryViewIdentity historyView;
    std::optional<unsigned> historySubmittedSlot;
    std::uint64_t historySubmission = 0, historyEligible = 0, historyRequests = 0, historyHits = 0;
    std::vector<ShadowHistoryCaster> historyCasters;
    // Engine-owned shadow map sampled by the material descriptor sets.
    VkImageView imageView = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    std::array<std::unique_ptr<ShadowTileBounds>, kMaxFramesInFlight> bounds;
    std::unique_ptr<ObjectShadowAtlas> objectAtlas;
    std::array<VkImageView, kMaxFramesInFlight> objectShadowBoundViews{};
    bool objectShadowPrepared = false;
    unsigned objectShadowMaxDimension = 0;
    std::vector<ObjectShadowPage> objectShadowPages;
    std::uint32_t cascadeResolution = 1024;
    std::uint32_t activeShadowCascades = kShadowCascadeCount;
    MainLightShadowFilter filter = MainLightShadowFilter::ContactHardening;
    std::array<std::array<float, 16>, kShadowCascadeCount> cascadeLightViewProjections{};
    std::array<float, kShadowCascadeCount> cascadeSplits{};
    std::vector<std::uint8_t> instanceShadowCascadeMasks;
    std::array<scene::FrustumPlanes, kShadowCascadeCount> cascadeFrusta{};
};

} // namespace azurerender::mesh
