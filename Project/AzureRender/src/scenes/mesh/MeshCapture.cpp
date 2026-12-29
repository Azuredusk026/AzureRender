#include "scenes/mesh/MeshCapture.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "scenes/mesh/MeshAssetLoader.hpp"
#include "render/ViewFogBindingJson.hpp"
#include "scenes/CharacterProgramOptions.hpp"
#include <ostream>
#include <nlohmann/json.hpp>

namespace azurerender::mesh {
namespace {
nlohmann::json shadowRuns(const MeshResources& resources, const ShadowSubmissions& history) {
    auto runs = nlohmann::json::array();
    for (unsigned i = 0; i < history.count; ++i) {
        const auto& run = history.runs[i];
        auto emitters = nlohmann::json::array();
        for (unsigned page = 0; page < run.ids.size(); ++page) {
            if (!((run.points | run.spots) & (1U << page))) continue;
            nlohmann::json source{{"page", page}, {"views", (run.points & (1U << page)) ? 6 : 1},
                                  {"stableId", run.ids[page]}};
            for (const auto& light : resources.view.scene.lights) {
                if (MeshLighting::stableSceneLightId(light.id) == run.ids[page]) {
                    source["id"] = light.id;
                    break;
                }
            }
            emitters.push_back(std::move(source));
        }
        runs.push_back({{"frames", run.frames}, {"filter", run.filter}, {"objectMask", run.objects},
                        {"lights", std::move(emitters)}});
    }
    return {{"runs", std::move(runs)}, {"overflowFrames", history.overflowFrames}};
}
} // namespace

void appendMeshCapture(std::ostream& json, const MeshResources& resources, const MeshFeatureSet& features,
                       const MeshAssetLoader& loader) {
    using Report = SceneDiagnostics;
    const auto slot = static_cast<unsigned>(resources.view.currentFrame);
    std::vector<Report::Mesh> meshes;
    meshes.reserve(resources.inventory.meshes.size() - 1);
    for (std::size_t key = 1; key < resources.inventory.meshes.size(); ++key)
        meshes.push_back({resources.inventory.meshes[key], resources.inventory.materials.range(key).first});
    const Report::Geometry geometry{resources.inventory.meshes.front(), meshes, resources.geometry.sceneInstances,
                                    resources.geometry.snapshot.get()};
    const Report::Lighting lighting{resources.surface.surfaceRadiance.get(),
                                    resources.surface.radianceSelection,
                                    kSurfaceRadianceFrameSelection && kSurfaceRadianceDiagnostics ? 32U : 1U,
                                    resources.surface.singlePassOpaquePrepared,
                                    resources.surface.singlePassOpaqueActive,
                                    resources.surface.opaqueRadiance != nullptr,
                                    resources.surface.opaqueRadianceActive,
                                    resources.surface.opaqueRadiance
                                        ? resources.surface.opaqueRadiance->buffer(0).size *
                                              mesh::kMaxFramesInFlight
                                        : 0,
                                    resources.shadows.history.get(),
                                    resources.shadows.historyRequests,
                                    resources.shadows.historyEligible,
                                    resources.shadows.historyHits};
    std::uint64_t vertices = 0, bytes = 0;
    if (resources.bindings.computeSkinningEnabled) {
        for (const auto& buffer : resources.geometry.skinnedVertexBuffers)
            bytes += buffer.size;
        for (const auto& dispatch : resources.geometry.dispatches)
            vertices += std::uint64_t(dispatch.parameters.vertexCount) * dispatch.parameters.instanceCount;
    }
    const auto& bounds = resources.shadows.bounds.at(slot);
    const auto& sort = resources.surface.gpuTransparentTickets[slot];
    const Report::GeometryStats stats{
        resources.inventory.loadedResourceMeshKeys.size(),
        resources.view.transforms.statistics(),
        resources.inventory.loadedBindPoses.size(),
        resources.geometry.bindPoseCachedCopies,
        resources.geometry.bindPoseSharedInstances,
        resources.bindings.computeSkinningEnabled ? resources.geometry.dispatches.size() : 0,
        vertices,
        bytes,
        resources.bindings.computeSkinningEnabled ? resources.geometry.staticSkinningOutputs.at(slot).reusedCount()
                                                  : 0,
        resources.bindings.computeSkinningEnabled
            ? resources.geometry.staticSkinningOutputs.at(slot).reusedVertexCount()
            : 0,
        bounds ? bounds->tilesPerGroup() : 0,
        sort.has_value(),
        resources.surface.gpuTransparentSort ? resources.surface.gpuTransparentSort->bytes() : 0,
        sort ? sort->vertexCount : 0,
        resources.surface.gpuTransparentFallback,
        resources.geometry.jointCapacity,
        resources.geometry.vertexCapacity};
    const Report::Frame frame{slot,
                              resources.geometry.occlusion,
                              resources.geometry.motion,
                              resources.view.materialFrame(resources.geometry.motion.enabled()).temporalSamples,
                              resources.bindings.sampling,
                              resources.view.qaIsolationMode,
                              resources.view.scene.irradianceVolume.sampling,
                              resources.lighting.irradianceClipmapActive,
                              !resources.lighting.irradianceVariants.empty(),
                              !resources.lighting.irradianceVolume.cells.empty()};
    const auto extent = resources.reflection.screenReflectionPrepared()
                            ? resources.reflection.screenReflectionOutput(0).extent
                            : VkExtent2D{};
    const Report::Reflection reflection{
        resources.surface.surfaceFormat == VK_FORMAT_R32G32B32A32_SFLOAT,
        resources.reflection.screenReflectionPrepared(),
        resources.reflection.active[slot],
        resources.reflection.shadingActive[slot],
        resources.reflection.projectedReflections != nullptr,
        resources.reflection.settings[slot].algorithm,
        features.reflections.screenReflectionProducer(slot),
        features.reflections.screenReflectionFallback(slot),
        resources.reflection.screenReflectionTemporalPrepared(),
        resources.reflection.historyValid[slot],
        resources.reflection.historyPreparation,
        resources.reflection.historySubmission,
        resources.reflection.inputSubmissions[slot],
        resources.reflection.motionUvOffsets[slot],
        resources.reflection.ownedMotion != nullptr,
        resources.reflection.reprojection ? resources.reflection.reprojection->byteSize() : 0,
        resources.reflection.preparation,
        resources.reflection.projectedReflections ? resources.reflection.projectedReflections->levels()
        : resources.reflection.screenReflections  ? resources.reflection.screenReflections->levels()
                                                  : 0,
        extent.width,
        extent.height,
        resources.reflection.projectedReflections ? resources.reflection.projectedReflections->imageByteBudget()
        : resources.reflection.screenReflections  ? resources.reflection.screenReflections->imageByteBudget()
                                                  : 0};
    const Report::Raster raster{
        resources.surface.snapshotMultisampling.get(),
        static_cast<unsigned>(resources.view.rasterizationSamples),
        resources.outline.projection.get(),
        resources.view.settings->shadowDistance,
        resources.shadows.cascadeSplits,
        // Retain the tooling total for the eight camera blocks. Sky detail
        // and reference pages have independent, separately reported storage.
        sizeof(ViewUniforms) + sizeof(LightingUniforms) + sizeof(FaceSdfUniforms) + sizeof(PlanarParameters) +
            sizeof(SkyUniforms) + sizeof(ReferenceRasterProjectionParameters) + sizeof(ReflectionUniforms) +
            sizeof(SurfaceUniforms),
        {{"ViewUniforms", sizeof(ViewUniforms)},
         {"LightingUniforms", sizeof(LightingUniforms)},
         {"FaceSdfUniforms", sizeof(FaceSdfUniforms)},
         {"PlanarUniforms", sizeof(PlanarParameters)},
         {"SkyUniforms", sizeof(SkyUniforms)},
         {"ReferenceCameraUniforms", sizeof(ReferenceRasterProjectionParameters)},
         {"ReflectionUniforms", sizeof(ReflectionUniforms)},
         {"SurfaceUniforms", sizeof(SurfaceUniforms)},
         {"SkyDetailUniforms", sizeof(SkyDetailUniform)},
         {"ObjectRasterUniforms", sizeof(SceneReferenceObjectShadowRasterArray)}},
        resources.surface.referenceCameraPrepared,
        bool(resources.surface.referenceCamera),
        resources.surface.referenceCamera && (resources.surface.referenceProjectedSurface ||
                                              resources.view.settings->outline.silhouetteWidthPixels > 0),
        resources.view.scene.viewFog,
        resources.lighting.fog != nullptr,
        resources.lighting.fog ? resources.lighting.fog->match : FogViewMatch::Disabled,
        resources.shadows.objectShadowPrepared,
        resources.shadows.objectShadowPrepared && resources.device.rhi->supportsExactDepthBias(),
        resources.shadows.objectAtlas ? resources.shadows.objectAtlas->depthBytes() : 0,
        resources.inventory.platformPrepared};
    const Report::Materials materials{resources.inventory.materials, resources.inventory.pixels.get(),
                                      loader.timings(), loader.decodedBytes(), mesh::kTextureBindingLayoutVersion};
    json << "  \"shadowSubmissions\": " << shadowRuns(resources, features.shadows.submissions()).dump() << ",\n"
         << "  \"staticOpaqueHits\": " << resources.surface.staticDraws.opaqueHits() << ",\n"
         << "  \"staticShadowHits\": " << resources.surface.staticDraws.shadowHits() << ",\n";
    Report::appendCaptureManifestFields(
        json, geometry, lighting, stats, frame, reflection, raster, materials,
        resources.view.playback.clipForMesh(0, resources.inventory.meshes.front().animations.size()));
}

} // namespace azurerender::mesh
