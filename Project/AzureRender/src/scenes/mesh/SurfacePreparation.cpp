#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "assets/AssetDeformation.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/StableDepthOrder.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "resources/BinaryFile.hpp"
#include <algorithm>

namespace azurerender {
using namespace internal;
void OpaqueAndTransparentFeature::prepare(const SceneFrameData& frame) {
    prepareTransparentIndices();
    const auto occlusion = skin_.occlusion.output(frame.currentFrame);
    if (surface_.radianceSelection.enabled()) {
        surface_.radianceSelection.prepare(frame.currentFrame, occlusion.buffer, occlusion.capacity,
                                           occlusion.count, view_.settings->screenSpaceReflection,
                                           view_.settings->sceneLightingEnabled, view_.qaIsolationMode,
                                           view_.qaEffectMode);
    }
}

bool OpaqueAndTransparentFeature::prepareGpuTransparentIndices(std::size_t total, const Vector3& forward) {
    surface_.gpuTransparentInstances.clear();
    std::uint64_t vertices = 0;
    for (const auto& instance : skin_.sceneInstances) {
        const auto& topology = surface_.transparentTopologies[instance.meshKey];
        if (topology.vertices.empty()) continue;
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        vertices += topology.vertices.size();
        surface_.gpuTransparentInstances.push_back(
            {instance.meshKey, instance.model, pose.pose.get(), pose.jointBase, pose.morph});
    }
    if (vertices < 16384 || total / 3 < 4096) {
        surface_.gpuTransparentFallback = "below-gpu-work-threshold";
        return false;
    }
    const auto fail = [&](const std::string& reason) {
        if (surface_.gpuTransparentFallback != reason)
            RuntimeDiagnostics::instance().print("render", "GPU transparent preparation fallback: " + reason);
        surface_.gpuTransparentFallback = reason;
        return false;
    };
    if (!surface_.gpuTransparentSort && !surface_.gpuTransparentAttempted) {
        surface_.gpuTransparentAttempted = true;
        try {
            const auto capacity = [](std::uint64_t value, std::uint32_t maximum) {
                if (value > maximum) throw std::length_error("Transparent workload exceeds GPU capacity");
                const auto requested = std::min<std::uint64_t>(maximum, value * 2);
                std::uint32_t result = 1;
                while (result < requested)
                    result *= 2;
                return result;
            };
            GpuTransparentSortLimits limits;
            limits.vertices = capacity(vertices, 1048576);
            limits.triangles = capacity(total / 3, 1048576);
            limits.instances = capacity(surface_.gpuTransparentInstances.size(), 65536);
            limits.slots = static_cast<unsigned>(mesh::kMaxFramesInFlight);
            GpuTransparentSortShaders shaders{
                readBinaryFile(bindings_.shaderDirectory + "/transparent_deform.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/transparent_depth_keys.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/transparent_index_scatter.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/stable_key_sort.comp.spv")};
            std::vector<GpuTransparentSortGeometry> sources;
            sources.reserve(surface_.transparentTopologies.size());
            for (std::size_t key = 0; key < surface_.transparentTopologies.size(); ++key) {
                const auto& mesh = inventory_.meshes.at(key);
                sources.push_back({&mesh, &surface_.transparentTopologies[key]});
            }
            surface_.gpuTransparentSort =
                std::make_unique<GpuTransparentIndexSort>(*device_.rhi, sources, limits, shaders);
            RuntimeDiagnostics::instance().print("render",
                                                 "GPU transparent preparation initialized: bytes=" +
                                                     std::to_string(surface_.gpuTransparentSort->bytes()));
        } catch (const std::exception& error) {
            return fail(error.what());
        }
    }
    if (!surface_.gpuTransparentSort) return false;
    for (std::size_t key = 0; key < surface_.transparentTopologies.size(); ++key) {
        const auto& mesh = inventory_.meshes.at(key);
        if (!surface_.gpuTransparentSort->matchesGeometry(static_cast<unsigned>(key), mesh,
                                                          surface_.transparentTopologies[key]))
            return fail("Transparent topology requires a source reload");
    }
    try {
        surface_.gpuTransparentTickets[view_.currentFrame] = surface_.gpuTransparentSort->prepare(
            static_cast<unsigned>(view_.currentFrame), skin_.jointBuffers[view_.currentFrame],
            surface_.gpuTransparentInstances, view_.cameraPosition, forward);
        surface_.gpuTransparentFallback.clear();
        return true;
    } catch (const std::exception& error) {
        return fail(error.what());
    }
}

void OpaqueAndTransparentFeature::prepareTransparentIndices() {
    surface_.gpuTransparentTickets[view_.currentFrame].reset();
    const std::size_t meshCount = inventory_.meshes.size();
    if (!surface_.transparentMeshCacheValid || surface_.transparentPrimitivesByMesh.size() != meshCount ||
        surface_.transparentTopologies.size() != meshCount) {
        surface_.transparentPrimitivesByMesh.assign(meshCount, {});
        surface_.transparentIndexCountByMesh.assign(meshCount, 0);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = inventory_.meshes.at(key);
            for (const auto& primitive : mesh.primitives)
                if (mesh.materials[primitive.materialIndex].alphaMode == AssetAlphaMode::Blend &&
                    !opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex])) {
                    surface_.transparentPrimitivesByMesh[key].push_back(&primitive);
                    surface_.transparentIndexCountByMesh[key] += primitive.indexCount;
                }
        }
        surface_.transparentTopologies.resize(meshCount);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = inventory_.meshes.at(key);
            const auto& primitives = surface_.transparentPrimitivesByMesh[key];
            auto& topology = surface_.transparentTopologies[key];
            bool matches = topology.prepared && topology.sourceIndices == mesh.indices.data() &&
                           topology.sourceIndexCount == mesh.indices.size() &&
                           topology.sourceVertexCount == mesh.vertices.size() &&
                           topology.primitives.size() == primitives.size();
            for (std::size_t i = 0; matches && i < primitives.size(); ++i)
                matches = topology.primitives[i].range.firstIndex == primitives[i]->firstIndex &&
                          topology.primitives[i].range.indexCount == primitives[i]->indexCount;
            if (!matches) {
                std::vector<TransparentPrimitiveRange> ranges;
                ranges.reserve(primitives.size());
                for (const auto* primitive : primitives)
                    ranges.push_back({primitive->firstIndex, primitive->indexCount});
                topology = prepareTransparentTopology(mesh.indices, mesh.vertices.size(), ranges);
            }
        }
        surface_.transparentMeshCacheValid = true;
    }
    surface_.transparentIndexOffsets.assign(skin_.sceneInstances.size(), 0);
    std::size_t total = 0;
    for (const auto& instance : skin_.sceneInstances) {
        surface_.transparentIndexOffsets[instance.sourceIndex] = total;
        total += surface_.transparentIndexCountByMesh[instance.meshKey];
    }
    surface_.transparentDrawsPrepared = total != 0;
    if (total == 0) {
        surface_.gpuTransparentFallback = "no-transparent-work";
        return;
    }
    const Vector3 cameraForward = normalize(subtract(view_.cameraTarget, view_.cameraPosition));
    if (prepareGpuTransparentIndices(total, cameraForward)) return;
    // Only the CPU sorter needs host-visible indices. Grow the retired
    // frame slot to the exact demand of every mesh instance, then reuse it.
    surface_.oitIndexBuffers.resize(mesh::kMaxFramesInFlight);
    auto& buffer = surface_.oitIndexBuffers.at(view_.currentFrame);
    if (buffer.size < total * sizeof(std::uint32_t)) {
        device_.allocator->destroyBuffer(buffer);
        buffer =
            device_.allocator->createBuffer(total * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    }
    for (const auto& instance : skin_.sceneInstances) {
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
        const auto& transparentPrimitives = surface_.transparentPrimitivesByMesh[instance.meshKey];
        if (transparentPrimitives.empty()) continue;
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        auto* output =
            static_cast<std::uint32_t*>(buffer.mapped) + surface_.transparentIndexOffsets[instance.sourceIndex];
        writeSortedTransparentIndices(
            surface_.transparentTopologies[instance.meshKey],
            [&](std::uint32_t index) {
                return transformPosition(instance.model,
                                         deformedVertexPosition(mesh, index, pose.pose.get(), pose.morph));
            },
            view_.cameraPosition, cameraForward, output, surface_.transparencyScratch, device_.preparationWorkers);
    }
}

void OpaqueAndTransparentFeature::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (surface_.staticOpaqueDeclared)
        surface_.staticDraws.submit(submission);
    else
        surface_.staticDraws.invalidate();
    surface_.staticOpaqueDeclared = false;
    surface_.referencePass.submit(submission);
}

void OpaqueAndTransparentFeature::onFrameAbandoned() noexcept {
    surface_.staticDraws.abandon();
    surface_.staticOpaqueDeclared = false;
    surface_.referencePass.abandon();
}
} // namespace azurerender
