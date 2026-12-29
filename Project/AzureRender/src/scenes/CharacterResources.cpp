#include "scenes/mesh/MeshPrograms.hpp"
#include "render/MorphGpuData.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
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

void mesh::MeshPrograms::createShadingBuffers(float maximumSamplerLodBias) {
    // One typed, immutable record per stable asset material index.
    std::vector<PackedMaterialSurfaceProfile> profiles;
    const auto appendProfiles = [&](const LoadedAsset& mesh) {
        for (const auto& material : mesh.materials) {
            const auto layer = material.environmentLighting.reflectionLayer;
            if (layer && (!data_.bindings.probeFieldTexture ||
                          *layer >= data_.bindings.probeFieldTexture->image().arrayLayers))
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
    for (const auto& mesh : data_.inventory.meshes)
        appendProfiles(mesh);
    const auto profileBytes = sizeof(PackedMaterialSurfaceProfile) * profiles.size();
    if (profiles.empty() || profiles.size() > std::numeric_limits<std::uint32_t>::max() / 2 ||
        (data_.lighting.irradianceBufferBudget && profileBytes > data_.lighting.irradianceBufferBudget))
        throw std::runtime_error("Material surface table exceeds the device storage budget");
    data_.bindings.materialSurfaceProfiles =
        data_.device.allocator->createBuffer(profileBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    std::memcpy(data_.bindings.materialSurfaceProfiles.mapped, profiles.data(), profileBytes);
    data_.device.allocator->flush(data_.bindings.materialSurfaceProfiles, 0, profileBytes);
    const VkDeviceSize lightBytes = sizeof(RenderLightGpu) * mesh::kMaxSceneLights;
    const VkDeviceSize clusterHeaderBytes = sizeof(std::array<std::uint32_t, 2>) * mesh::kClusterGridX *
                                            mesh::kClusterGridY * mesh::kClusterGridZ *
                                            ClusteredLightGrid::kReceiverRangeCount;
    const VkDeviceSize clusterIndexBytes = sizeof(std::uint32_t) * mesh::kMaxClusterLightIndices;
    data_.lighting.lightBuffers.resize(mesh::kMaxFramesInFlight);
    data_.lighting.clusterHeaderBuffers.resize(mesh::kMaxFramesInFlight);
    data_.lighting.clusterIndexBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        data_.lighting.lightBuffers[index] =
            data_.device.allocator->createBuffer(lightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        data_.lighting.clusterHeaderBuffers[index] =
            data_.device.allocator->createBuffer(clusterHeaderBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        data_.lighting.clusterIndexBuffers[index] =
            data_.device.allocator->createBuffer(clusterIndexBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
}

void mesh::MeshPrograms::createUniformBuffers(bool referenceObjectRaster, float maximumSamplerLodBias) {
    if (!data_.view.features.depthOnly) createShadingBuffers(maximumSamplerLodBias);
    const VkDeviceSize size = sizeof(mesh::UniformBufferObject) +
                              (referenceObjectRaster ? sizeof(SceneReferenceObjectShadowRasterArray) : 0);
    data_.bindings.uniformBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        data_.bindings.uniformBuffers[index] =
            data_.device.allocator->createBuffer(size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
    }
    data_.surface.materialOriginNodes.clear();
    for (const auto& mesh : data_.inventory.meshes)
        data_.surface.materialOriginNodes.push_back(materialOriginNodes(mesh));
    std::uint64_t originRecords = 0;
    if (std::any_of(data_.surface.materialOriginNodes.begin(), data_.surface.materialOriginNodes.end(),
                    [](const auto& nodes) { return !nodes.empty(); })) {
        const scene::ResourceLayout layout(data_.view.scene);
        for (const auto& node : data_.view.scene.nodes) {
            const auto key = layout.meshKey(node.resourceId);
            if (key < data_.surface.materialOriginNodes.size())
                originRecords +=
                    data_.surface.materialOriginNodes[key].size() *
                    (data_.view.scene.nodes.size() == 1 ? std::uint64_t(data_.geometry.qaInstanceCount) : 1U);
        }
    } else
        data_.surface.materialOriginNodes.clear();
    const auto capacity =
        std::max<std::size_t>(data_.geometry.qaInstanceCount, data_.view.scene.nodes.size()) + originRecords;
    if (capacity > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("Material origin frame buffer exceeds GPU indexing");
    if (originRecords && data_.lighting.irradianceBufferBudget &&
        capacity * sizeof(mesh::InstanceGpuData) > data_.lighting.irradianceBufferBudget)
        throw std::length_error("Material origin instances exceed the device storage range");
    data_.geometry.instanceCapacity = static_cast<std::uint32_t>(capacity);
    data_.geometry.instanceBuffers.resize(mesh::kMaxFramesInFlight);
    for (std::size_t index = 0; index < mesh::kMaxFramesInFlight; ++index) {
        data_.geometry.instanceBuffers[index] = data_.device.allocator->createBuffer(
            static_cast<VkDeviceSize>(data_.geometry.instanceCapacity) * sizeof(mesh::InstanceGpuData),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
}

void mesh::MeshPrograms::rebuildSceneBindings() {
    data_.surface.radianceSelection.invalidateBindings();
    data_.surface.visibilityBound.fill(std::nullopt);
    data_.shadows.objectShadowBoundViews.fill(VK_NULL_HANDLE);
    const auto write = [this](const SceneDescriptorBindings::Sets& sets) { writeSceneDescriptors(sets); };
    if (data_.bindings.descriptors.layout()) {
        data_.bindings.descriptors.rebuild(write);
    } else {
        SceneDescriptorLayout layout;
        layout.slots = mesh::kMaxFramesInFlight;
        layout.materials = data_.inventory.materials.size();
        layout.indexedReserve = data_.bindings.indexedMaterialReserve;
        layout.bindless = data_.bindings.bindlessTextures;
        layout.probeField = data_.bindings.probeFieldActive;
        layout.fog = static_cast<bool>(data_.lighting.fog);
        layout.clipmap = data_.lighting.irradianceClipmapActive;
        layout.objectShadows = data_.shadows.objectShadowPrepared;
        layout.outlineProjection = data_.outline.projectionEnabled;
        layout.opaqueRadiance = data_.surface.opaqueRadianceCapable;
        layout.surfaceRadiance = data_.surface.surfaceRadianceCapable;
        layout.diagnostics = kSurfaceRadianceDiagnostics;
        layout.frameSelection = kSurfaceRadianceFrameSelection;
        layout.shadowHistory = static_cast<bool>(data_.shadows.history);
        data_.bindings.descriptors.initialize(*data_.device.rhi, layout, write);
    }
    data_.surface.visibilityBound.fill(false);
    if (data_.view.features.reflections) features_.reflections.bindDescriptors();
    data_.shadows.objectShadowBoundViews.fill(
        data_.shadows.objectShadowPrepared && data_.shadows.objectAtlas->view() ? data_.shadows.objectAtlas->view()
                                                                                : data_.shadows.imageView);
}

void mesh::MeshPrograms::writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets) {
    using Writer = SceneDescriptorWriter;
    std::optional<Writer::Projection> projection;
    if (data_.outline.projectionEnabled)
        projection.emplace(
            Writer::Projection{data_.outline.projection->buffer(), data_.outline.projection->masks()});
    const Writer writer(*data_.device.rhi,
                        {data_.inventory.materials.entries(),
                         data_.view.features.depthOnly ? data_.inventory.materials.fallback()
                                                       : Writer::Texture{data_.bindings.environmentTexture.view,
                                                                         data_.bindings.environmentTexture.sampler},
                         data_.view.features.depthOnly ? data_.inventory.materials.fallback()
                                                       : Writer::Texture{data_.bindings.toonRampTexture.view,
                                                                         data_.bindings.toonRampTexture.sampler},
                         data_.bindings.materialSurfaceProfiles, projection ? &*projection : nullptr},
                        data_.bindings.bindlessTextures, data_.bindings.indexedMaterialReserve);
    const auto geometry = [&](unsigned slot) -> Writer::Geometry {
        return {data_.geometry.jointBuffers[slot],
                data_.bindings.computeSkinningEnabled ? data_.geometry.skinnedVertexBuffers[slot]
                                                      : data_.inventory.gpu->at(0).vertices,
                data_.geometry.morphTargetBuffer,
                data_.geometry.morphWeightBuffers[slot],
                data_.geometry.instanceBuffers[slot],
                static_cast<VkDeviceSize>(data_.geometry.instanceCapacity) * sizeof(mesh::InstanceGpuData)};
    };
    if (data_.view.features.depthOnly) {
        for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot)
            writer.writeDepthSlot(sets, slot, data_.bindings.uniformBuffers[slot], geometry(slot));
        return;
    }
    const Writer::Texture probe =
        data_.bindings.probeFieldTexture
            ? Writer::Texture{data_.bindings.probeFieldTexture->view(), data_.bindings.probeFieldTexture->sampler()}
            : Writer::Texture{data_.bindings.environmentCube->view(), data_.bindings.environmentCube->sampler()};
    std::optional<VkImageView> atlas;
    if (data_.shadows.objectShadowPrepared)
        atlas = data_.shadows.objectAtlas->view() ? data_.shadows.objectAtlas->view() : data_.shadows.imageView;
    for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot) {
        const auto& irradiance = !data_.lighting.grids.empty()      ? data_.lighting.grids.at(slot)
                                 : data_.lighting.irradianceClipmap ? data_.lighting.irradianceClipmap->parameters()
                                                                    : data_.lighting.irradianceBuffer;
        const auto& depth = data_.surface.overlaySceneDepth[slot];
        const auto fogDepth = data_.lighting.fog && data_.surface.snapshotMultisampling
                                  ? data_.surface.snapshotMultisampling->sourceView(slot, 2)
                                  : depth.view;
        std::optional<Writer::History> history;
        if (data_.shadows.history)
            history.emplace(Writer::History{data_.shadows.history->buffer(slot ^ 1U, 0),
                                            data_.shadows.history->buffer(slot, 0),
                                            data_.shadows.historyInputs.at(slot)});
        Writer::Surface surface;
        if (data_.surface.surfaceRadiance) {
            for (unsigned i = 0; i < SurfaceRadianceCache::kAttachments; ++i)
                surface.attachments[i] = {data_.surface.surfaceRadiance->texture(slot, i).view,
                                          data_.surface.surfaceRadiance->sampler()};
            if (data_.surface.surfaceRadiance->statisticsEnabled())
                surface.statistics = &data_.surface.surfaceRadiance->statisticsBuffer(slot);
            if (data_.surface.surfaceRadiance->selectionEnabled())
                surface.selection = &data_.surface.surfaceRadiance->selectionBuffer(slot);
        }
        writer.writeSlot(sets, slot, data_.bindings.uniformBuffers[slot], geometry(slot),
                         {probe, data_.bindings.probeFieldTexture ? &data_.bindings.probeFieldBuffer : nullptr,
                          data_.lighting.irradianceClipmap.get(), irradiance, data_.lighting.lightBuffers[slot],
                          data_.lighting.clusterHeaderBuffers[slot], data_.lighting.clusterIndexBuffers[slot]},
                         {data_.view.features.shadows
                              ? Writer::Texture{data_.shadows.imageView, data_.shadows.sampler}
                              : data_.inventory.materials.fallback(),
                          data_.view.features.shadows ? data_.shadows.bounds[slot]->buffer()
                                                      : data_.bindings.fallbacks.emptyBounds,
                          atlas,
                          {data_.inventory.materials.fallback().view, data_.surface.referenceObjectIdFallbackView},
                          history ? &*history : nullptr,
                          data_.view.features.shadows},
                         {{depth.view, depth.sampler},
                          data_.surface.opaqueColor[slot].view,
                          data_.bindings.fallbacks.storageView,
                          data_.lighting.fog ? &data_.lighting.fog->gpu : nullptr,
                          fogDepth,
                          data_.reflection.planar ? data_.reflection.planar->view(slot) : VK_NULL_HANDLE},
                         {data_.surface.opaqueRadiance ? &data_.surface.opaqueRadiance->buffer(slot) : nullptr,
                          data_.surface.surfaceRadiance ? &surface : nullptr});
    }
}

void mesh::MeshPrograms::releaseBindings() {
    for (auto& buffer : data_.bindings.uniformBuffers) {
        data_.device.allocator->destroyBuffer(buffer);
    }
    data_.bindings.uniformBuffers.clear();
    data_.device.allocator->destroyBuffer(data_.bindings.materialSurfaceProfiles);
    data_.surface.gpuTransparentSort.reset();
    data_.surface.gpuTransparentTickets = {};
    data_.surface.gpuTransparentInstances.clear();
    data_.surface.gpuTransparentAttempted = false;
    data_.surface.gpuTransparentFallback.clear();
    for (auto& buffer : data_.surface.oitIndexBuffers) {
        data_.device.allocator->destroyBuffer(buffer);
    }
    data_.surface.oitIndexBuffers.clear();
    data_.surface.materialOriginInstances.reset();
    data_.surface.materialOriginNodes.clear();
    for (auto& buffer : data_.lighting.lightBuffers) {
        data_.device.allocator->destroyBuffer(buffer);
    }
    data_.lighting.lightBuffers.clear();
    for (auto& buffer : data_.lighting.clusterHeaderBuffers) {
        data_.device.allocator->destroyBuffer(buffer);
    }
    data_.lighting.clusterHeaderBuffers.clear();
    for (auto& buffer : data_.lighting.clusterIndexBuffers) {
        data_.device.allocator->destroyBuffer(buffer);
    }
    data_.lighting.clusterIndexBuffers.clear();
    data_.surface.transparentPrimitivesByMesh.clear();
}

} // namespace azurerender
