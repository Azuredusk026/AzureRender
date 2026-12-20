#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/RenderMath.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "render/SkinnedVertex.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "scenes/CharacterProgramOptions.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace azurerender {
using namespace internal;

namespace {
std::vector<std::uint32_t> materialOriginNodes(const LoadedAsset& mesh) {
    std::vector<std::uint32_t> result;
    for (const auto& material : mesh.materials)
        if (material.nprDiffuse.rimOrigin.present) {
            const auto node = material.nprDiffuse.rimOrigin.node;
            if (node >= mesh.nodes.size())
                throw std::invalid_argument("Material rim origin node is outside the model");
            result.push_back(node);
        }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}
} // namespace

static_assert(sizeof(AssetVertex) == 27 * sizeof(std::uint32_t));

void CharacterSceneRenderer::createUniformBuffers(bool referenceObjectRaster, float maximumSamplerLodBias) {
    // One typed, immutable record per stable asset material index.
    std::vector<PackedMaterialSurfaceProfile> profiles;
    const auto appendProfiles = [&](const LoadedAsset& mesh) {
        for (const auto& material : mesh.materials) {
            const auto layer = material.environmentLighting.reflectionLayer;
            if (layer && (!probeFieldTexture_ || *layer >= probeFieldTexture_->image().arrayLayers))
                throw std::runtime_error("Material " + material.name +
                                         " reflectionLayer exceeds the scene reflection field");
            auto profile = packMaterialSurfaceProfile(material);
            if (material.projectedHairRamp.axisDiagonalPrimaryTextureFootprint) {
                for (float& bias : profile.rows[12])
                    bias = std::clamp(bias, -maximumSamplerLodBias, maximumSamplerLodBias);
            }
            profiles.push_back(profile);
        }
    };
    for (const auto& mesh : sceneMeshes_) appendProfiles(mesh);
    const auto profileBytes = sizeof(PackedMaterialSurfaceProfile) * profiles.size();
    if (profiles.empty() || profiles.size() > std::numeric_limits<std::uint32_t>::max() / 2 ||
        (irradianceBufferBudget_ && profileBytes > irradianceBufferBudget_))
        throw std::runtime_error("Material surface table exceeds the device storage budget");
    materialSurfaceProfiles_ = allocator_->createBuffer(profileBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    std::memcpy(materialSurfaceProfiles_.mapped, profiles.data(), profileBytes);
    allocator_->flush(materialSurfaceProfiles_, 0, profileBytes);
    const VkDeviceSize size =
        sizeof(UniformBufferObject) + (referenceObjectRaster ? sizeof(SceneReferenceObjectShadowRasterArray) : 0);
    uniformBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        uniformBuffers_[index] = allocator_->createBuffer(size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
    }
    const VkDeviceSize lightBytes = sizeof(RenderLightGpu) * kMaxSceneLights;
    const VkDeviceSize clusterHeaderBytes = sizeof(std::array<std::uint32_t, 2>) * kClusterGridX * kClusterGridY *
                                            kClusterGridZ * ClusteredLightGrid::kReceiverRangeCount;
    const VkDeviceSize clusterIndexBytes = sizeof(std::uint32_t) * kMaxClusterLightIndices;
    lightBuffers_.resize(kMaxFramesInFlight);
    clusterHeaderBuffers_.resize(kMaxFramesInFlight);
    clusterIndexBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        lightBuffers_[index] = allocator_->createBuffer(lightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        clusterHeaderBuffers_[index] =
            allocator_->createBuffer(clusterHeaderBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        clusterIndexBuffers_[index] =
            allocator_->createBuffer(clusterIndexBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    materialOriginNodes_.clear();
    for (const auto& mesh : sceneMeshes_) materialOriginNodes_.push_back(materialOriginNodes(mesh));
    std::uint64_t originRecords = 0;
    if (std::any_of(materialOriginNodes_.begin(), materialOriginNodes_.end(),
                    [](const auto& nodes) { return !nodes.empty(); })) {
        const scene::ResourceLayout layout(scene_);
        for (const auto& node : scene_.nodes) {
            const auto key = layout.meshKey(node.resourceId);
            if (key < materialOriginNodes_.size())
                originRecords += materialOriginNodes_[key].size() *
                                 (scene_.nodes.size() == 1 ? std::uint64_t(qaInstanceCount_) : 1U);
        }
    } else
        materialOriginNodes_.clear();
    const auto capacity = std::max<std::size_t>(qaInstanceCount_, scene_.nodes.size()) + originRecords;
    if (capacity > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("Material origin frame buffer exceeds GPU indexing");
    if (originRecords && irradianceBufferBudget_ && capacity * sizeof(InstanceGpuData) > irradianceBufferBudget_)
        throw std::length_error("Material origin instances exceed the device storage range");
    instanceCapacity_ = static_cast<std::uint32_t>(capacity);
    instanceBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        instanceBuffers_[index] =
            allocator_->createBuffer(static_cast<VkDeviceSize>(instanceCapacity_) * sizeof(InstanceGpuData),
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
}

void CharacterSceneRenderer::createJointBuffers() {
    if (sceneMeshes_.front().jointMatrices.empty()) {
        throw std::runtime_error("Asset has no joint-matrix fallback");
    }
    jointCapacity_ = 0;
    vertexCapacity_ = 0;
    std::vector<std::uint32_t> instanceCounts(sceneMeshes_.size(),
                                              scene_.nodes.size() == 1 ? qaInstanceCount_ : 0U);
    if (scene_.nodes.size() != 1) {
        for (const auto& node : scene_.nodes) {
            const auto it = loadedResourceMeshKeys_.find(node.resourceId);
            if (it != loadedResourceMeshKeys_.end()) ++instanceCounts.at(it->second);
        }
    }
    for (std::size_t key = 0; key < sceneMeshes_.size(); ++key) {
        const auto& mesh = sceneMeshes_.at(key);
        const auto count = instanceCounts[key];
        jointCapacity_ += static_cast<std::uint32_t>(mesh.jointMatrices.size()) * std::max(count, 1U);
        vertexCapacity_ += static_cast<std::uint32_t>(mesh.vertices.size()) * std::max(count, 1U);
    }
    jointBuffers_.resize(kMaxFramesInFlight);
    for (auto& buffer : jointBuffers_)
        buffer =
            allocator_->createBuffer(sizeof(std::array<float, 16>) * static_cast<VkDeviceSize>(jointCapacity_),
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
}

void CharacterSceneRenderer::rebuildSceneBindings() {
    reflectionDescriptorPublished_.fill(false);
    radianceSelection_.invalidateBindings();
    referenceMaterialVisibilityBound_.fill(std::nullopt);
    objectShadowBoundViews_.fill(VK_NULL_HANDLE);
    const auto write = [this](const SceneDescriptorBindings::Sets& sets) { writeSceneDescriptors(sets); };
    if (sceneBindings_.layout()) {
        sceneBindings_.rebuild(write);
    } else {
        SceneDescriptorLayout layout;
        layout.slots = kMaxFramesInFlight;
        layout.materials = totalMaterialCount();
        layout.indexedReserve = indexedMaterialReserve_;
        layout.bindless = bindlessTextures_;
        layout.probeField = probeFieldActive_;
        layout.fog = static_cast<bool>(viewFog_);
        layout.clipmap = irradianceClipmapActive_;
        layout.objectShadows = objectShadowPrepared_;
        layout.outlineProjection = outlineProjectionEnabled_;
        layout.opaqueRadiance = opaqueRadianceCapable_;
        layout.surfaceRadiance = surfaceRadianceCapable_;
        layout.diagnostics = kSurfaceRadianceDiagnostics;
        layout.frameSelection = kSurfaceRadianceFrameSelection;
        layout.shadowHistory = static_cast<bool>(shadowHistory_);
        sceneBindings_.initialize(*rhi_, layout, write);
    }
    referenceMaterialVisibilityBound_.fill(false);
    if (planar_) planar_->initialize(shaderDirectory_, sceneBindings_.layout(), bindlessTextures_);
    objectShadowBoundViews_.fill(objectShadowPrepared_ && objectShadowAtlas_->view() ? objectShadowAtlas_->view()
                                                                                     : shadowImageView_);
}

void CharacterSceneRenderer::writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets) {
    using Writer = SceneDescriptorWriter;
    std::optional<Writer::Projection> projection;
    if (outlineProjectionEnabled_)
        projection.emplace(Writer::Projection{outlineProjection_->buffer(), outlineProjection_->masks()});
    const Writer writer(*rhi_,
                        {materialTable_.entries(),
                         {environmentTexture_.view, environmentTexture_.sampler},
                         {toonRampTexture_.view, toonRampTexture_.sampler},
                         materialSurfaceProfiles_,
                         projection ? &*projection : nullptr},
                        bindlessTextures_, indexedMaterialReserve_);
    const Writer::Texture probe =
        probeFieldTexture_ ? Writer::Texture{probeFieldTexture_->view(), probeFieldTexture_->sampler()}
                           : Writer::Texture{reflectionProbeTexture_->view(), reflectionProbeTexture_->sampler()};
    std::optional<VkImageView> atlas;
    if (objectShadowPrepared_) atlas = objectShadowAtlas_->view() ? objectShadowAtlas_->view() : shadowImageView_;
    for (unsigned slot = 0; slot < kMaxFramesInFlight; ++slot) {
        const auto& irradiance = !irradianceFrameBuffers_.empty() ? irradianceFrameBuffers_.at(slot)
                                  : irradianceClipmap_ ? irradianceClipmap_->parameters() : irradianceBuffer_;
        const auto& depth = overlaySceneDepth_[slot];
        const auto fogDepth =
            viewFog_ && snapshotMultisampling_ ? snapshotMultisampling_->sourceView(slot, 2) : depth.view;
        std::optional<Writer::History> history;
        if (shadowHistory_)
            history.emplace(Writer::History{shadowHistory_->buffer(slot ^ 1U, 0), shadowHistory_->buffer(slot, 0),
                                            shadowHistoryInputs_.at(slot)});
        Writer::Surface surface;
        if (surfaceRadiance_) {
            for (unsigned i = 0; i < SurfaceRadianceCache::kAttachments; ++i)
                surface.attachments[i] = {surfaceRadiance_->texture(slot, i).view, surfaceRadiance_->sampler()};
            if (surfaceRadiance_->statisticsEnabled())
                surface.statistics = &surfaceRadiance_->statisticsBuffer(slot);
            if (surfaceRadiance_->selectionEnabled())
                surface.selection = &surfaceRadiance_->selectionBuffer(slot);
        }
        writer.writeSlot(
            sets, slot, uniformBuffers_[slot],
            {jointBuffers_[slot], computeSkinningEnabled_ ? skinnedVertexBuffers_[slot] : meshes_->at(0).vertices,
             morphTargetBuffer_, morphWeightBuffers_[slot], instanceBuffers_[slot],
             static_cast<VkDeviceSize>(instanceCapacity_) * sizeof(InstanceGpuData)},
            {probe, probeFieldTexture_ ? &probeFieldBuffer_ : nullptr, irradianceClipmap_.get(), irradiance,
             lightBuffers_[slot], clusterHeaderBuffers_[slot], clusterIndexBuffers_[slot]},
            {{shadowImageView_, shadowSampler_},
             shadowBounds_[slot]->buffer(),
             atlas,
             {materialTable_.fallback().view, referenceObjectIdFallbackView_},
             history ? &*history : nullptr},
            {{depth.view, depth.sampler},
             opaqueSceneColor_[slot].view,
             reflectionFallbackView_,
             viewFog_ ? &viewFog_->gpu : nullptr,
             fogDepth, planar_ ? planar_->view(slot) : VK_NULL_HANDLE},
            {opaqueRadiance_ ? &opaqueRadiance_->buffer(slot) : nullptr, surfaceRadiance_ ? &surface : nullptr});
    }
}

void CharacterSceneRenderer::destroyResources() {
    instanceSnapshot_.reset();
    sceneTransforms_.clear();
    loadedResourceMeshKeys_.clear();
    cachedMeshFrameInfo_.clear();
    cachedNodeMeshKeys_.clear();
    cachedNodeOrder_.clear();
    cachedNodeVisibility_.clear();
    cachedNodeLayoutValid_ = false;
    transparentMeshCacheValid_ = false;
    transparentIndexCountByMesh_.clear();
    loadedAnimations_.clear();
    loadedBindPoses_.clear();
    bindPoseCachedCopies_ = 0;
    bindPoseSharedInstances_ = 0;
    releaseGraphicsPipelines();
    viewFog_.reset();
    motion_.releaseTarget();
    destroyOverlayDepth();
    for (auto& resources : gpuCullingFrames_) resources.reset();
    gpuCullingCapacities_.fill(0);
    if (rhi_ == nullptr) {
        return;
    }
    for (auto& bounds : shadowBounds_) bounds.reset();
    objectShadowAtlas_.reset();
    objectShadowPages_.clear();
    objectShadowPrepared_ = false;
    objectShadowBoundViews_.fill(VK_NULL_HANDLE);
    sceneBindings_.reset();
    if (skinningPipeline_ != VK_NULL_HANDLE) {
        rhi_->destroyPipeline(skinningPipeline_);
        skinningPipeline_ = VK_NULL_HANDLE;
    }
    if (skinningPipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(skinningPipelineLayout_);
        skinningPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (skinningDescriptorPool_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorPool(skinningDescriptorPool_);
        skinningDescriptorPool_ = VK_NULL_HANDLE;
    }
    if (skinningDescriptorSetLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorSetLayout(skinningDescriptorSetLayout_);
        skinningDescriptorSetLayout_ = VK_NULL_HANDLE;
    }
    skinningDescriptorSets_.clear();
    for (auto& buffer : uniformBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    uniformBuffers_.clear();
    allocator_->destroyBuffer(materialSurfaceProfiles_);
    gpuTransparentSort_.reset();
    gpuTransparentTickets_ = {};
    gpuTransparentInstances_.clear();
    gpuTransparentAttempted_ = false;
    gpuTransparentFallback_.clear();
    for (auto& buffer : jointBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    jointBuffers_.clear();
    allocator_->destroyBuffer(morphTargetBuffer_);
    for (auto& buffer : morphWeightBuffers_) allocator_->destroyBuffer(buffer);
    morphGpuMeshes_.clear();
    for (auto& buffer : oitIndexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    oitIndexBuffers_.clear();
    for (auto& buffer : instanceBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    instanceBuffers_.clear();
    materialOriginInstances_.reset();
    materialOriginNodes_.clear();
    for (auto& buffer : lightBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    lightBuffers_.clear();
    for (auto& buffer : clusterHeaderBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    clusterHeaderBuffers_.clear();
    for (auto& buffer : clusterIndexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    clusterIndexBuffers_.clear();
    for (auto& buffer : skinnedVertexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    skinnedVertexBuffers_.clear();
    abandonSkinningOutputs();
    for (auto& cache : staticSkinningOutputs_) cache.reset();
    transparentPrimitivesByMesh_.clear();
    sceneMeshes_.resize(1);
    meshes_.reset();
    outlineProjection_.reset();
    outlineProjectionEnabled_ = false;
    materialTable_.clear();
    for (auto& material : sceneMeshes_.front().materials)
        for (auto& prepared : material.preparedPixels) prepared.reset();
    materialPixelPool_.reset();
    if (iblPrefilterPipeline_ != VK_NULL_HANDLE) {
        rhi_->destroyPipeline(iblPrefilterPipeline_);
        iblPrefilterPipeline_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterPipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(iblPrefilterPipelineLayout_);
        iblPrefilterPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterPool_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorPool(iblPrefilterPool_);
        iblPrefilterPool_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterSetLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorSetLayout(iblPrefilterSetLayout_);
        iblPrefilterSetLayout_ = VK_NULL_HANDLE;
    }
    for (VkImageView view : environmentPrefilterViews_) {
        rhi_->destroyImageView(view);
    }
    environmentPrefilterViews_.clear();
    if (environmentBaseMipView_ != VK_NULL_HANDLE) {
        rhi_->destroyImageView(environmentBaseMipView_);
        environmentBaseMipView_ = VK_NULL_HANDLE;
    }
    rhi_->destroySampler(environmentTexture_.sampler);
    reflectionProbeTexture_.reset();
    probeFieldTexture_.reset();
    probeFieldActive_ = false;
    allocator_->destroyBuffer(probeFieldBuffer_);
    probeFieldBuffer_ = {};
    irradianceClipmap_.reset();
    irradianceClipmapActive_ = false;
    irradianceClipmapDimensions_ = {1, 1, 1};
    allocator_->destroyBuffer(irradianceBuffer_);
    irradianceBuffer_ = {};
    irradianceVolume_ = {};
    for (auto& buffer : irradianceFrameBuffers_) allocator_->destroyBuffer(buffer);
    irradianceFrameBuffers_.clear();
    indirectLight_.reset();
    indirectLightOffset_ = 0;
    irradianceFrameSelections_.clear();
    irradianceVariants_.clear();
    activeIrradianceVariant_.reset();
    rhi_->destroyImageView(environmentTexture_.view);
    allocator_->destroyImage(environmentTexture_.image);
    rhi_->destroySampler(toonRampTexture_.sampler);
    rhi_->destroyImageView(toonRampTexture_.view);
    allocator_->destroyImage(toonRampTexture_.image);
}

} // namespace azurerender
