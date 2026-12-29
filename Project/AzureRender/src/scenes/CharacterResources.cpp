#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/MaterialOrigin.hpp"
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
        if (const auto node = materialOriginNode(material)) {
            if (*node >= mesh.nodes.size())
                throw std::invalid_argument("Material origin node is outside the model");
            result.push_back(*node);
        }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}
} // namespace

static_assert(sizeof(AssetVertex) == 27 * sizeof(std::uint32_t));

void CharacterSceneRenderer::createShadingBuffers(float maximumSamplerLodBias) {
    // One typed, immutable record per stable asset material index.
    std::vector<PackedMaterialSurfaceProfile> profiles;
    const auto appendProfiles = [&](const LoadedAsset& mesh) {
        for (const auto& material : mesh.materials) {
            const auto layer = material.environmentLighting.reflectionLayer;
            if (layer && (!bindings_.probeFieldTexture || *layer >= bindings_.probeFieldTexture->image().arrayLayers))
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
    for (const auto& mesh : inventory_.meshes) appendProfiles(mesh);
    const auto profileBytes = sizeof(PackedMaterialSurfaceProfile) * profiles.size();
    if (profiles.empty() || profiles.size() > std::numeric_limits<std::uint32_t>::max() / 2 ||
        (lighting_.irradianceBufferBudget && profileBytes > lighting_.irradianceBufferBudget))
        throw std::runtime_error("Material surface table exceeds the device storage budget");
    bindings_.materialSurfaceProfiles = device_.allocator->createBuffer(profileBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    std::memcpy(bindings_.materialSurfaceProfiles.mapped, profiles.data(), profileBytes);
    device_.allocator->flush(bindings_.materialSurfaceProfiles, 0, profileBytes);
    const VkDeviceSize lightBytes = sizeof(RenderLightGpu) * mesh::kMaxSceneLights;
    const VkDeviceSize clusterHeaderBytes = sizeof(std::array<std::uint32_t, 2>) * mesh::kClusterGridX * mesh::kClusterGridY *
                                            mesh::kClusterGridZ * ClusteredLightGrid::kReceiverRangeCount;
    const VkDeviceSize clusterIndexBytes = sizeof(std::uint32_t) * mesh::kMaxClusterLightIndices;
    lighting_.lightBuffers.resize(mesh::kMaxFramesInFlight);
    lighting_.clusterHeaderBuffers.resize(mesh::kMaxFramesInFlight);
    lighting_.clusterIndexBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        lighting_.lightBuffers[index] = device_.allocator->createBuffer(lightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        lighting_.clusterHeaderBuffers[index] =
            device_.allocator->createBuffer(clusterHeaderBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        lighting_.clusterIndexBuffers[index] =
            device_.allocator->createBuffer(clusterIndexBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
}

void CharacterSceneRenderer::createUniformBuffers(bool referenceObjectRaster, float maximumSamplerLodBias) {
    if (!view_.features.depthOnly) createShadingBuffers(maximumSamplerLodBias);
    const VkDeviceSize size =
        sizeof(mesh::UniformBufferObject) + (referenceObjectRaster ? sizeof(SceneReferenceObjectShadowRasterArray) : 0);
    bindings_.uniformBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        bindings_.uniformBuffers[index] = device_.allocator->createBuffer(size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
    }
    surface_.materialOriginNodes.clear();
    for (const auto& mesh : inventory_.meshes) surface_.materialOriginNodes.push_back(materialOriginNodes(mesh));
    std::uint64_t originRecords = 0;
    if (std::any_of(surface_.materialOriginNodes.begin(), surface_.materialOriginNodes.end(),
                    [](const auto& nodes) { return !nodes.empty(); })) {
        const scene::ResourceLayout layout(view_.scene);
        for (const auto& node : view_.scene.nodes) {
            const auto key = layout.meshKey(node.resourceId);
            if (key < surface_.materialOriginNodes.size())
                originRecords += surface_.materialOriginNodes[key].size() *
                                 (view_.scene.nodes.size() == 1 ? std::uint64_t(skin_.qaInstanceCount) : 1U);
        }
    } else
        surface_.materialOriginNodes.clear();
    const auto capacity = std::max<std::size_t>(skin_.qaInstanceCount, view_.scene.nodes.size()) + originRecords;
    if (capacity > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("Material origin frame buffer exceeds GPU indexing");
    if (originRecords && lighting_.irradianceBufferBudget && capacity * sizeof(mesh::InstanceGpuData) > lighting_.irradianceBufferBudget)
        throw std::length_error("Material origin instances exceed the device storage range");
    skin_.instanceCapacity = static_cast<std::uint32_t>(capacity);
    skin_.instanceBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        skin_.instanceBuffers[index] =
            device_.allocator->createBuffer(static_cast<VkDeviceSize>(skin_.instanceCapacity) * sizeof(mesh::InstanceGpuData),
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
}

void CharacterSceneRenderer::rebuildSceneBindings() {
    surface_.radianceSelection.invalidateBindings();
    surface_.visibilityBound.fill(std::nullopt);
    shadows_.objectShadowBoundViews.fill(VK_NULL_HANDLE);
    const auto write = [this](const SceneDescriptorBindings::Sets& sets) { writeSceneDescriptors(sets); };
    if (bindings_.descriptors.layout()) {
        bindings_.descriptors.rebuild(write);
    } else {
        SceneDescriptorLayout layout;
        layout.slots = mesh::kMaxFramesInFlight;
        layout.materials = totalMaterialCount();
        layout.indexedReserve = bindings_.indexedMaterialReserve;
        layout.bindless = bindings_.bindlessTextures;
        layout.probeField = bindings_.probeFieldActive;
        layout.fog = static_cast<bool>(lighting_.fog);
        layout.clipmap = lighting_.irradianceClipmapActive;
        layout.objectShadows = shadows_.objectShadowPrepared;
        layout.outlineProjection = outline_.projectionEnabled;
        layout.opaqueRadiance = surface_.opaqueRadianceCapable;
        layout.surfaceRadiance = surface_.surfaceRadianceCapable;
        layout.diagnostics = kSurfaceRadianceDiagnostics;
        layout.frameSelection = kSurfaceRadianceFrameSelection;
        layout.shadowHistory = static_cast<bool>(shadows_.history);
        bindings_.descriptors.initialize(*device_.rhi, layout, write);
    }
    surface_.visibilityBound.fill(false);
    if (view_.features.reflections) reflectionFeature_.bindDescriptors();
    shadows_.objectShadowBoundViews.fill(shadows_.objectShadowPrepared && shadows_.objectAtlas->view() ? shadows_.objectAtlas->view()
                                                                                     : shadows_.imageView);
}

void CharacterSceneRenderer::writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets) {
    using Writer = SceneDescriptorWriter;
    std::optional<Writer::Projection> projection;
    if (outline_.projectionEnabled)
        projection.emplace(Writer::Projection{outline_.projection->buffer(), outline_.projection->masks()});
    const Writer writer(*device_.rhi,
                        {inventory_.materials.entries(),
                         view_.features.depthOnly ? inventory_.materials.fallback()
                                                  : Writer::Texture{bindings_.environmentTexture.view, bindings_.environmentTexture.sampler},
                         view_.features.depthOnly ? inventory_.materials.fallback()
                                                  : Writer::Texture{bindings_.toonRampTexture.view, bindings_.toonRampTexture.sampler},
                         bindings_.materialSurfaceProfiles,
                         projection ? &*projection : nullptr},
                        bindings_.bindlessTextures, bindings_.indexedMaterialReserve);
    const auto geometry = [&](unsigned slot) -> Writer::Geometry {
        return {skin_.jointBuffers[slot], bindings_.computeSkinningEnabled ? skin_.skinnedVertexBuffers[slot] : inventory_.gpu->at(0).vertices,
             skin_.morphTargetBuffer, skin_.morphWeightBuffers[slot], skin_.instanceBuffers[slot],
             static_cast<VkDeviceSize>(skin_.instanceCapacity) * sizeof(mesh::InstanceGpuData)};
    };
    if (view_.features.depthOnly) {
        for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot)
            writer.writeDepthSlot(sets, slot, bindings_.uniformBuffers[slot], geometry(slot));
        return;
    }
    const Writer::Texture probe =
        bindings_.probeFieldTexture ? Writer::Texture{bindings_.probeFieldTexture->view(), bindings_.probeFieldTexture->sampler()}
                           : Writer::Texture{bindings_.environmentCube->view(), bindings_.environmentCube->sampler()};
    std::optional<VkImageView> atlas;
    if (shadows_.objectShadowPrepared) atlas = shadows_.objectAtlas->view() ? shadows_.objectAtlas->view() : shadows_.imageView;
    for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot) {
        const auto& irradiance = !lighting_.grids.empty() ? lighting_.grids.at(slot)
                                  : lighting_.irradianceClipmap ? lighting_.irradianceClipmap->parameters() : lighting_.irradianceBuffer;
        const auto& depth = surface_.overlaySceneDepth[slot];
        const auto fogDepth =
            lighting_.fog && surface_.snapshotMultisampling ? surface_.snapshotMultisampling->sourceView(slot, 2) : depth.view;
        std::optional<Writer::History> history;
        if (shadows_.history)
            history.emplace(Writer::History{shadows_.history->buffer(slot ^ 1U, 0), shadows_.history->buffer(slot, 0),
                                            shadows_.historyInputs.at(slot)});
        Writer::Surface surface;
        if (surface_.surfaceRadiance) {
            for (unsigned i = 0; i < SurfaceRadianceCache::kAttachments; ++i)
                surface.attachments[i] = {surface_.surfaceRadiance->texture(slot, i).view, surface_.surfaceRadiance->sampler()};
            if (surface_.surfaceRadiance->statisticsEnabled())
                surface.statistics = &surface_.surfaceRadiance->statisticsBuffer(slot);
            if (surface_.surfaceRadiance->selectionEnabled())
                surface.selection = &surface_.surfaceRadiance->selectionBuffer(slot);
        }
        writer.writeSlot(
            sets, slot, bindings_.uniformBuffers[slot],
            geometry(slot),
            {probe, bindings_.probeFieldTexture ? &bindings_.probeFieldBuffer : nullptr, lighting_.irradianceClipmap.get(), irradiance,
             lighting_.lightBuffers[slot], lighting_.clusterHeaderBuffers[slot], lighting_.clusterIndexBuffers[slot]},
            {view_.features.shadows ? Writer::Texture{shadows_.imageView, shadows_.sampler}
                                    : inventory_.materials.fallback(),
             view_.features.shadows ? shadows_.bounds[slot]->buffer() : bindings_.fallbacks.emptyBounds,
             atlas,
             {inventory_.materials.fallback().view, surface_.referenceObjectIdFallbackView},
             history ? &*history : nullptr, view_.features.shadows},
            {{depth.view, depth.sampler},
             surface_.opaqueColor[slot].view,
             bindings_.fallbacks.storageView,
             lighting_.fog ? &lighting_.fog->gpu : nullptr,
             fogDepth, reflection_.planar ? reflection_.planar->view(slot) : VK_NULL_HANDLE},
            {surface_.opaqueRadiance ? &surface_.opaqueRadiance->buffer(slot) : nullptr, surface_.surfaceRadiance ? &surface : nullptr});
    }
}

void CharacterSceneRenderer::destroyResources(const RenderContext& context) {
    skin_.snapshot.reset();
    view_.transforms.clear();
    inventory_.loadedResourceMeshKeys.clear();
    skin_.cachedMeshFrameInfo.clear();
    skin_.cachedNodeMeshKeys.clear();
    skin_.cachedNodeOrder.clear();
    skin_.cachedNodeVisibility.clear();
    skin_.cachedNodeLayoutValid = false;
    surface_.transparentMeshCacheValid = false;
    surface_.transparentIndexCountByMesh.clear();
    inventory_.loadedAnimations.clear();
    inventory_.loadedBindPoses.clear();
    skin_.bindPoseCachedCopies = 0;
    skin_.bindPoseSharedInstances = 0;
    if (view_.features.depthOnly) depthOnly_.detach(context);
    else releaseGraphicsPipelines();
    lighting_.fog.reset();
    skin_.motion.releaseTarget();
    if (view_.features.reflections) reflectionFeature_.detach(context);
    if (!view_.features.depthOnly) surfaces_.detach(context);
    if (view_.features.shadows) shadowFeature_.detach(context);
    if (view_.features.outline) outlineFeature_.detach(context);
    bindings_.descriptors.reset();
    if (!view_.features.depthOnly) bindings_.fallbacks.reset(device_);
    skinningFeature_.detach(context);
    for (auto& buffer : bindings_.uniformBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    bindings_.uniformBuffers.clear();
    device_.allocator->destroyBuffer(bindings_.materialSurfaceProfiles);
    surface_.gpuTransparentSort.reset();
    surface_.gpuTransparentTickets = {};
    surface_.gpuTransparentInstances.clear();
    surface_.gpuTransparentAttempted = false;
    surface_.gpuTransparentFallback.clear();
    for (auto& buffer : surface_.oitIndexBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    surface_.oitIndexBuffers.clear();
    surface_.materialOriginInstances.reset();
    surface_.materialOriginNodes.clear();
    for (auto& buffer : lighting_.lightBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    lighting_.lightBuffers.clear();
    for (auto& buffer : lighting_.clusterHeaderBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    lighting_.clusterHeaderBuffers.clear();
    for (auto& buffer : lighting_.clusterIndexBuffers) {
        device_.allocator->destroyBuffer(buffer);
    }
    lighting_.clusterIndexBuffers.clear();
    surface_.transparentPrimitivesByMesh.clear();
    inventory_.meshes.resize(1);
    inventory_.gpu.reset();
    inventory_.materials.clear();
    for (auto& material : inventory_.meshes.front().materials)
        for (auto& prepared : material.preparedPixels) prepared.reset();
    inventory_.pixels.reset();
    if (bindings_.iblPrefilterPipeline != VK_NULL_HANDLE) {
        device_.rhi->destroyPipeline(bindings_.iblPrefilterPipeline);
        bindings_.iblPrefilterPipeline = VK_NULL_HANDLE;
    }
    if (bindings_.iblPrefilterPipelineLayout != VK_NULL_HANDLE) {
        device_.rhi->destroyPipelineLayout(bindings_.iblPrefilterPipelineLayout);
        bindings_.iblPrefilterPipelineLayout = VK_NULL_HANDLE;
    }
    if (bindings_.iblPrefilterPool != VK_NULL_HANDLE) {
        device_.rhi->destroyDescriptorPool(bindings_.iblPrefilterPool);
        bindings_.iblPrefilterPool = VK_NULL_HANDLE;
    }
    if (bindings_.iblPrefilterSetLayout != VK_NULL_HANDLE) {
        device_.rhi->destroyDescriptorSetLayout(bindings_.iblPrefilterSetLayout);
        bindings_.iblPrefilterSetLayout = VK_NULL_HANDLE;
    }
    for (VkImageView view : bindings_.environmentPrefilterViews) {
        device_.rhi->destroyImageView(view);
    }
    bindings_.environmentPrefilterViews.clear();
    if (bindings_.environmentBaseMipView != VK_NULL_HANDLE) {
        device_.rhi->destroyImageView(bindings_.environmentBaseMipView);
        bindings_.environmentBaseMipView = VK_NULL_HANDLE;
    }
    device_.rhi->destroySampler(bindings_.environmentTexture.sampler);
    bindings_.environmentCube.reset();
    bindings_.probeFieldTexture.reset();
    bindings_.probeFieldActive = false;
    device_.allocator->destroyBuffer(bindings_.probeFieldBuffer);
    bindings_.probeFieldBuffer = {};
    lighting_.irradianceClipmap.reset();
    lighting_.irradianceClipmapActive = false;
    lighting_.irradianceClipmapDimensions = {1, 1, 1};
    device_.allocator->destroyBuffer(lighting_.irradianceBuffer);
    lighting_.irradianceBuffer = {};
    lighting_.irradianceVolume = {};
    for (auto& buffer : lighting_.grids) device_.allocator->destroyBuffer(buffer);
    lighting_.grids.clear();
    lighting_.indirectLight.reset();
    lighting_.indirectLightOffset = 0;
    lighting_.selections.clear();
    lighting_.irradianceVariants.clear();
    lighting_.activeIrradianceVariant.reset();
    device_.rhi->destroyImageView(bindings_.environmentTexture.view);
    device_.allocator->destroyImage(bindings_.environmentTexture.image);
    device_.rhi->destroySampler(bindings_.toonRampTexture.sampler);
    device_.rhi->destroyImageView(bindings_.toonRampTexture.view);
    device_.allocator->destroyImage(bindings_.toonRampTexture.image);
}

} // namespace azurerender
