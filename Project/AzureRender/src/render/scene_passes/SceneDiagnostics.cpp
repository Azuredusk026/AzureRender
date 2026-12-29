#include "render/scene_passes/SceneDiagnostics.hpp"
#include "assets/MaterialPixelStorage.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "foundation/ImmutableBytes.hpp"
#include "render/LightBuffer.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/ObjectShadowAtlas.hpp"
#include "render/OutlineProjectionResources.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/SceneMultisampling.hpp"
#include "render/ShadowHistoryCache.hpp"
#include "render/SkinnedVertex.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "render/ViewFogGpu.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "render/scene_passes/SceneRadianceSelection.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
namespace azurerender {

std::uint64_t SceneDiagnostics::materialSourcePixelBytes(const LoadedAsset& asset) {
    std::uint64_t bytes = 0;
    for (const auto& material : asset.materials) {
        for (std::size_t i = 0; i < static_cast<std::size_t>(AssetMaterial::PixelKind::OutlineMask); ++i)
            bytes += materialPixelLogicalBytes(material, static_cast<AssetMaterial::PixelKind>(i));
        if (material.outlineSurface.present)
            bytes += materialPixelLogicalBytes(material, AssetMaterial::PixelKind::OutlineMask);
    }
    return bytes;
}

void SceneDiagnostics::appendHudText(std::ostringstream& text, Playback playback) {
    std::array<std::size_t, 10> materialClassCounts{};
    const AssetMaterial* faceProfile = nullptr;
    const AssetMaterial* hairProfile = nullptr;
    for (const AssetMaterial& material : playback.asset.materials) {
        const std::size_t classIndex = static_cast<std::size_t>(material.materialClass);
        if (classIndex < materialClassCounts.size()) {
            ++materialClassCounts[classIndex];
        }
        if (material.materialClass == AssetMaterialClass::Face) {
            faceProfile = &material;
        } else if (material.materialClass == AssetMaterialClass::Hair) {
            hairProfile = &material;
        }
    }
    std::string animationName = "NONE";
    float animationDuration = 0.0F;
    float animationPlayhead = 0.0F;
    if (!playback.asset.animations.empty()) {
        const AssetAnimation& animation = playback.asset.animations[playback.index];
        animationName = animation.name.empty() ? "UNNAMED" : animation.name;
        animationDuration = std::max(animation.endTime - animation.startTime, 0.0F);
        if (animationDuration > 1.0e-8F) {
            animationPlayhead = std::fmod(std::max(playback.time, 0.0F), animationDuration);
        }
    }
    text << "ANIM : " << animationName << "  " << std::fixed << std::setprecision(2) << animationPlayhead
         << '/' << animationDuration << " S  " << (playback.playing ? "PLAYING" : "PAUSED") << '\n';
    text << "MAT V1: SKIN " << materialClassCounts[1] << " FACE " << materialClassCounts[2] << " HAIR "
         << materialClassCounts[3] << " FABRIC " << materialClassCounts[4] << " METAL "
         << materialClassCounts[5] << " EYE " << materialClassCounts[6] << " OVERLAY "
         << materialClassCounts[7] << '\n';
    if (faceProfile != nullptr && hairProfile != nullptr) {
        text << "MAT PARAM: FACE T" << faceProfile->styleParameters[0] << " S"
             << faceProfile->styleParameters[2] << " R" << faceProfile->styleParameters[3] << " | HAIR T"
             << hairProfile->styleParameters[0] << " S" << hairProfile->styleParameters[2] << " R"
             << hairProfile->styleParameters[3] << '\n';
    }
}

namespace {
void appendLighting(std::ostream& json, const SceneDiagnostics::Lighting& lighting,
                    const SceneDiagnostics::Frame& frame, const SceneDiagnostics::Geometry& geometry) {
    const auto selected = lighting.surface ? lighting.surface->selectionStatistics()
                                           : SurfaceRadianceCache::SelectionStatistics{};
    json << "  \"surfaceRadianceSelection\": {\"enabled\": "
         << (lighting.surface && lighting.surface->selectionEnabled() ? "true" : "false")
         << ", \"prepared\": " << (lighting.selection.indirect(frame.slot) ? "true" : "false")
         << ", \"frames\": " << selected.frames << ", \"fastFrames\": " << selected.fastFrames
         << ", \"fullFrames\": " << selected.fullFrames << ", \"fastDraws\": " << selected.fastDraws
         << ", \"fullDraws\": " << selected.fullDraws << ", \"lastFastDraws\": " << selected.lastFastDraws
         << ", \"lastFullDraws\": " << selected.lastFullDraws
         << ", \"fastWitnesses\": " << selected.fastWitnesses
         << ", \"fullWitnesses\": " << selected.fullWitnesses
         << ", \"lastFastWitnesses\": " << selected.lastFastWitnesses
         << ", \"lastFullWitnesses\": " << selected.lastFullWitnesses
         << ", \"lastGlobalReasons\": " << selected.lastGlobalReasons
         << ", \"lastFallback\": " << (selected.lastFallback ? "true" : "false")
         << ", \"fallback\": " << std::quoted(lighting.selection.fallback()) << "},\n";
    const auto statistics =
        lighting.surface ? lighting.surface->statistics() : SurfaceRadianceCache::Statistics{};
    json << "  \"surfaceRadianceStatistics\": {\"enabled\": "
         << (lighting.surface && lighting.surface->statisticsEnabled() ? "true" : "false")
         << ", \"bytes\": " << (lighting.surface ? lighting.surface->statisticsBytes() : 0)
         << ", \"frames\": " << statistics.frames << ", \"producerStores\": " << statistics.producerStores
         << ", \"consumerVisits\": " << statistics.consumerVisits
         << ", \"eligibleRequests\": " << statistics.eligibleRequests
         << ", \"pixelMatches\": " << statistics.pixelMatches
         << ", \"quadMatches\": " << statistics.quadMatches
         << ", \"sampleSpacing\": " << lighting.sampleSpacing
         << ", \"failureAttempts\": " << (lighting.surface ? lighting.surface->lastDiagnosticAttempts() : 0)
         << ", \"failureCapacity\": " << (lighting.surface ? lighting.surface->diagnosticRecordCapacity() : 0)
         << ", \"failureSamples\": [";
    if (lighting.surface) {
        bool first = true;
        for (const auto& record : lighting.surface->diagnosticRecords()) {
            if (!first) json << ',';
            first = false;
            json << '[';
            for (unsigned i = 0; i < record.size(); ++i) {
                if (i) json << ',';
                json << record[i];
            }
            json << ']';
        }
    }
    json << "]" << ", \"overflow\": " << (statistics.overflow ? "true" : "false") << "},\n";
    json << "  \"uniqueMeshes\": " << geometry.additional.size() + 1 << ",\n"
         << "  \"singlePassOpaquePrepared\": " << (lighting.singlePrepared ? "true" : "false") << ",\n"
         << "  \"singlePassOpaqueActive\": " << (lighting.singleActive ? "true" : "false") << ",\n"
         << "  \"opaqueRadiancePrepared\": " << (lighting.opaquePrepared ? "true" : "false") << ",\n"
         << "  \"opaqueRadianceActive\": " << (lighting.opaqueActive ? "true" : "false") << ",\n"
         << "  \"opaqueRadianceBytes\": " << lighting.opaqueBytes << ",\n"
         << "  \"surfaceRadiancePrepared\": " << (lighting.surface ? "true" : "false") << ",\n"
         << "  \"surfaceRadianceBytes\": " << (lighting.surface ? lighting.surface->bytes() : 0) << ",\n"
         << "  \"surfaceRadianceIdentityVersion\": 1,\n"
         << "  \"shadowHistoryPrepared\": " << (lighting.history ? "true" : "false") << ",\n"
         << "  \"shadowHistoryBytes\": " << (lighting.history ? lighting.history->bytes() : 0) << ",\n"
         << "  \"shadowHistorySampledRequests\": " << lighting.requests << ",\n"
         << "  \"shadowHistorySampledEligible\": " << lighting.eligible << ",\n"
         << "  \"shadowHistorySampledHits\": " << lighting.hits << ",\n";
}

void appendPreparation(std::ostream& json, const SceneDiagnostics::GeometryStats& stats,
                       const SceneDiagnostics::Frame& frame) {
    json << "  \"loadedResourceIdentityEntries\": " << stats.identities << ",\n"
         << "  \"sceneTransformCachedNodes\": " << stats.transforms.nodes << ",\n"
         << "  \"sceneTransformReusedWorld\": " << stats.transforms.reusedWorld << ",\n"
         << "  \"sceneTransformLocalEvaluations\": " << stats.transforms.localEvaluations << ",\n"
         << "  \"sceneTransformFallback\": " << (stats.transforms.legacyFallback ? "true" : "false") << ",\n"
         << "  \"bindPoseCacheEntries\": " << stats.poses << ",\n"
         << "  \"bindPoseCachedCopies\": " << stats.copies << ",\n"
         << "  \"bindPoseSharedInstances\": " << stats.shared << ",\n"
         << "  \"computeSkinningPreparedDispatches\": " << stats.dispatches << ",\n"
         << "  \"computeSkinningPreparedVertices\": " << stats.vertices << ",\n"
         << "  \"computeSkinningVertexWords\": " << GpuSkinnedVertex::wordCount << ",\n"
         << "  \"shadowBoundsTilesPerGroup\": " << stats.tilesPerGroup << ",\n"
         << "  \"computeSkinningOutputBytes\": " << stats.outputBytes << ",\n"
         << "  \"gpuTransparentSortingPrepared\": " << (stats.sortPrepared ? "true" : "false") << ",\n"
         << "  \"gpuTransparentSortingBytes\": " << stats.sortBytes << ",\n"
         << "  \"gpuTransparentSortingVertices\": " << stats.sortVertices << ",\n"
         << "  \"gpuTransparentSortingFallback\": " << std::quoted(stats.sortFallback) << ",\n";
    const auto computedView = frame.sampling.viewDiagnostics(frame.slot);
    json << "  \"defaultIsolationPipelines\": " << frame.sampling.isolation().size() << ",\n"
         << "  \"defaultIsolationSelected\": "
         << (frame.isolationMode == 0 && !frame.sampling.isolation().empty() ? "true" : "false") << ",\n"
         << "  \"defaultIsolationFallback\": " << std::quoted(frame.sampling.isolationFallback()) << ",\n"
         << "  \"computedMaterialViewPipelines\": " << computedView.pipelines << ",\n"
         << "  \"computedMaterialViewFrameEligible\": " << (computedView.frameEligible ? "true" : "false")
         << ",\n"
         << "  \"computedMaterialViewRequestsTotal\": " << computedView.requests << ",\n"
         << "  \"computedMaterialViewSelectionsTotal\": " << computedView.selections << ",\n"
         << "  \"computedMaterialViewFallback\": " << std::quoted(computedView.fallback) << ",\n"
         << "  \"conservativeOcclusionPrepared\": "
         << (frame.occlusion.prepared(frame.slot) ? "true" : "false") << ",\n"
         << "  \"mainDepthSplitRecorded\": " << (frame.occlusion.recorded(frame.slot) ? "true" : "false")
         << ",\n"
         << "  \"conservativeOcclusionCommands\": " << (frame.occlusion.output(frame.slot).count) << ",\n"
         << "  \"conservativeOcclusionLastZeroCommands\": " << frame.occlusion.lastZeroCommands(frame.slot)
         << ",\n"
         << "  \"conservativeOcclusionFallback\": " << std::quoted(frame.occlusion.fallback()) << ",\n"
         << "  \"staticSkinningReusedInstances\": " << stats.reusedInstances << ",\n"
         << "  \"staticSkinningReusedVertices\": " << stats.reusedVertices << ",\n"
         << "  \"motionPreviousValidObjects\": " << frame.motion.previousValidObjects() << ",\n"
         << "  \"motionOutputActive\": " << (frame.motion.enabled() ? "true" : "false") << ",\n"
         << "  \"motionDescriptorWrites\": "
         << (frame.motion.enabled() ? frame.motion.encoder().descriptorWriteCount() : 0) << ",\n"
         << "  \"motionDescriptorReuses\": "
         << (frame.motion.enabled() ? frame.motion.encoder().descriptorReuseCount() : 0) << ",\n"
         << "  \"temporalMaterialSamples\": " << (frame.temporalSamples ? "true" : "false") << ",\n";
}

void appendReflection(std::ostream& json, const SceneDiagnostics::Reflection& reflection,
                      const SceneDiagnostics::Frame& frame) {
    json << "  \"reflectionSurfaceSnapshot\": " << (reflection.snapshot ? "true" : "false") << ",\n"
         << "  \"screenReflectionComputePrepared\": " << (reflection.prepared ? "true" : "false") << ",\n"
         << "  \"screenReflectionAlgorithmRequested\": "
         << std::quoted(screenSpaceReflectionAlgorithmName(reflection.requested)) << ",\n"
         << "  \"screenReflectionAlgorithm\": "
         << std::quoted(reflection.shading
                            ? (reflection.active && reflection.projected ? "projected" : "linear")
                            : "disabled")
         << ",\n"
         << "  \"screenReflectionProducer\": " << std::quoted(reflection.producer) << ",\n"
         << "  \"screenReflectionFallback\": " << nlohmann::json(reflection.fallback).dump() << ",\n"
         << "  \"screenReflectionComputeActive\": " << (reflection.active ? "true" : "false") << ",\n"
         << "  \"screenReflectionTemporalPrepared\": " << (reflection.temporal ? "true" : "false") << ",\n"
         << "  \"screenReflectionTemporalActive\": "
         << (reflection.temporal && reflection.active ? "true" : "false") << ",\n"
         << "  \"screenReflectionTemporalPreparation\": " << std::quoted(reflection.historyPreparation)
         << ",\n"
         << "  \"screenReflectionHistoryValid\": " << (reflection.historyValid ? "true" : "false") << ",\n"
         << "  \"screenReflectionHistorySubmission\": " << reflection.submission << ",\n"
         << "  \"screenReflectionHistoryInputSubmission\": " << reflection.input << ",\n"
         << "  \"screenReflectionMotionUvOffset\": " << nlohmann::json(reflection.offset).dump() << ",\n"
         << "  \"screenReflectionOwnsMotion\": " << (reflection.ownsMotion ? "true" : "false") << ",\n"
         << "  \"screenReflectionMotionBytes\": "
         << (reflection.temporal && frame.motion.target() ? frame.motion.target()->byteSize() : 0) << ",\n"
         << "  \"screenReflectionReprojectionBytes\": " << reflection.reprojectionBytes << ",\n"
         << "  \"screenReflectionPreparation\": " << std::quoted(reflection.preparation) << ",\n"
         << "  \"screenReflectionLevels\": " << reflection.levels << ",\n"
         << "  \"screenReflectionWidth\": " << reflection.width << ",\n"
         << "  \"screenReflectionHeight\": " << reflection.height << ",\n"
         << "  \"screenReflectionImageBudgetBytes\": " << reflection.imageBytes << ",\n";
}

void appendPipelines(std::ostream& json, const SceneDiagnostics::Frame& frame) {
    const auto reportPrecision = json.precision();
    json << "  \"ordinaryOpaquePipelineCount\": "
         << std::count_if(frame.sampling.ordinary().begin(), frame.sampling.ordinary().end(),
                          [](auto p) { return p != VK_NULL_HANDLE; })
         << ",\n"
         << "  \"materialClassPipelineCount\": " <<
        [&] {
            unsigned count = 0;
            for (const auto& variants : frame.sampling.classes())
                for (auto p : variants)
                    count += p != VK_NULL_HANDLE;
            return count;
        }()
         << ",\n"
         << "  \"materialClassFeatureSpecializations\": " <<
        [&] {
            auto policies = nlohmann::json::array();
            for (unsigned index = 0; index < frame.sampling.classes().size(); ++index)
                if (std::any_of(frame.sampling.classes()[index].begin(),
                                frame.sampling.classes()[index].end(),
                                [](auto p) { return p != VK_NULL_HANDLE; })) {
                    const auto& policy = frame.sampling.classFeatures()[index];
                    policies.push_back({{"class", index},
                                        {"fixedMask", policy.fixedMask},
                                        {"fixedValue", policy.fixedValue}});
                }
            return policies.dump();
        }()
         << ",\n"
         << "  \"ordinaryOpaqueSnapshotPipelineCount\": "
         << std::count_if(frame.sampling.snapshots().begin(), frame.sampling.snapshots().end(),
                          [](auto p) { return p != VK_NULL_HANDLE; })
         << ",\n"
         << "  \"irradianceResourceKind\": "
         << std::quoted(frame.clipmap        ? "clipmap"
                        : frame.gridVariants ? "grid-variants"
                        : !frame.grid        ? "none"
                                             : "grid")
         << ",\n"
         << "  \"irradianceQueryScope\": \"physical-surface\",\n"
         << "  \"irradianceQuery\": {\"normalOffset\":"
         << std::setprecision(std::numeric_limits<float>::max_digits10) << frame.query.normalOffset
         << ",\"jitterAmplitude\":" << frame.query.jitterAmplitude << ",\"phase\":" << frame.query.phase
         << ",\"pixelOrigin\":"
         << std::quoted(frame.query.pixelOrigin == IrradianceQueryParameters::PixelOrigin::TopLeft
                            ? "top-left"
                            : "bottom-left")
         << ",\"jitterSpace\":"
         << std::quoted(frame.query.jitterSpace == IrradianceQueryParameters::JitterSpace::World ? "world"
                                                                                                 : "field")
         << "},\n"
         << std::setprecision(reportPrecision) << "  \"pixelIntegralPipelineCount\": "
         << (std::count_if(frame.sampling.integrals().begin(), frame.sampling.integrals().end(),
                           [](auto p) { return p != VK_NULL_HANDLE; }) +
             std::count_if(frame.sampling.integralSnapshots().begin(),
                           frame.sampling.integralSnapshots().end(),
                           [](auto p) { return p != VK_NULL_HANDLE; }))
         << ",\n"
         << "  \"temporalSamplingPattern\": " << std::quoted(kTemporalSamplingPattern) << ",\n"
         << "  \"motionResponseEncoding\": \"coverage-reactivity-v3\",\n"
         << "  \"temporalViewSubmission\": " << frame.motion.view().lastSubmission() << ",\n"
         << "  \"temporalCameraStateValid\": " << (frame.motion.view().committed() ? "true" : "false")
         << ",\n"
         << "  \"temporalViewSampleIndex\": "
         << (frame.motion.view().committed() ? frame.motion.view().committed()->sampleIndex : 0) << ",\n"
         << "  \"materialSurfaceProfileLayoutVersion\": " << PackedMaterialSurfaceProfile::kLayoutVersion
         << ",\n";
}

void appendMaterialOverrides(std::ostream& json, const SceneDiagnostics::Geometry& geometry) {
    const auto eachMesh = [&](const auto& append) {
        append(geometry.primary, 0);
        for (const auto& resource : geometry.additional)
            append(resource.asset, resource.globalMaterialBase);
    };
    json << "  \"materialCoverageSources\": " <<
        [&] {
            nlohmann::json values = nlohmann::json::array();
            const auto append = [&](const LoadedAsset& mesh, std::size_t base) {
                for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
                    const auto& material = mesh.materials[index];
                    if (!material.coverageTexture.present) continue;
                    values.push_back(
                        {{"materialIndex", base + index},
                         {"name", material.name},
                         {"channel",
                          material.coverageTexture.channel == AssetMaterial::CoverageTexture::Channel::Red
                              ? "red"
                              : "alpha"},
                         {"lodPolicy", material.coverageTexture.lodPolicy ==
                                               AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor
                                           ? "ellipse-major"
                                           : "device"},
                         {"width", material.metallicRoughnessWidth},
                         {"height", material.metallicRoughnessHeight},
                         {"authoredMipLevels", material.authoredMipLevels[2]},
                         {"sampler", material.textureSettings[2].describe()}});
                }
            };
            eachMesh(append);
            return values.dump();
        }()
         << ",\n"
         << "  \"nprRampCompositions\": " <<
        [&] {
            nlohmann::json values = nlohmann::json::array();
            const auto append = [&](const LoadedAsset& mesh, std::size_t base) {
                for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
                    const auto& material = mesh.materials[index];
                    if (!material.nprDiffuse.present ||
                        material.nprDiffuse.rampComposition == NprRampComposition::MaskVisibility)
                        continue;
                    values.push_back({{"materialIndex", base + index},
                                      {"name", material.name},
                                      {"rampComposition", material.nprDiffuse.rampComposition ==
                                                                  NprRampComposition::ViewFacingMask
                                                              ? "view-facing-mask"
                                                              : "view-ramp-alpha"}});
                }
            };
            eachMesh(append);
            return values.dump();
        }()
         << ",\n"
         << "  \"materialLightingReceivers\": " <<
        [&] {
            nlohmann::json values = nlohmann::json::array();
            const auto append = [&](const LoadedAsset& mesh, std::size_t base) {
                for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
                    const auto& material = mesh.materials[index];
                    const auto flags = materialEnvironmentFlags(material.environmentLighting);
                    if (flags == 0 && material.mainLightShadow == MaterialMainLightShadow::Scene) continue;
                    nlohmann::json value = {
                        {"materialIndex", base + index},
                        {"name", material.name},
                        {"diffuse", flags & 1 ? "global-environment" : "scene"},
                        {"reflection", flags & 2 ? "global-environment" : "scene"},
                        {"specularModel",
                         material.environmentLighting.fittedSpecular ? "ggx-multiscatter-fit" : "scene"},
                        {"mainLightShadow", material.mainLightShadow == MaterialMainLightShadow::ObjectShadow
                                                ? "object-shadow"
                                                : "scene"},
                        {"globalIntensity", nullptr}};
                    if (material.environmentLighting.reflectionLayer)
                        value["reflectionLayer"] = *material.environmentLighting.reflectionLayer;
                    if (material.environmentLighting.globalIntensity)
                        value["globalIntensity"] = *material.environmentLighting.globalIntensity;
                    values.push_back(std::move(value));
                }
            };
            eachMesh(append);
            return values.dump();
        }()
         << ",\n"
         << "  \"materialDisplayTransforms\": " <<
        [&] {
            nlohmann::json values = nlohmann::json::array();
            const auto append = [&](const LoadedAsset& mesh, std::size_t base) {
                for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
                    const auto& material = mesh.materials[index];
                    if (material.displayTransform != MaterialDisplayTransform::Scene)
                        values.push_back(
                            {{"materialIndex", base + index},
                             {"name", material.name},
                             {"displayTransform", materialDisplayTransformName(material.displayTransform)}});
                }
            };
            eachMesh(append);
            return values.dump();
        }()
         << ",\n"
         << "  \"materialRadianceScales\": " <<
        [&] {
            nlohmann::json values = nlohmann::json::array();
            const auto append = [&](const LoadedAsset& mesh, std::size_t base) {
                for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
                    const auto& material = mesh.materials[index];
                    if (material.radianceScale != 1)
                        values.push_back({{"materialIndex", base + index},
                                          {"name", material.name},
                                          {"radianceScale", material.radianceScale}});
                }
            };
            eachMesh(append);
            return values.dump();
        }()
         << ",\n";
}

void appendRaster(std::ostream& json, const SceneDiagnostics::Raster& raster,
                  const SceneDiagnostics::Geometry& geometry, const SceneDiagnostics::Materials& materials,
                  const SceneDiagnostics::GeometryStats& stats) {
    std::size_t triangles = 0, skinned = 0, transparent = 0;
    const auto& instances = geometry.snapshot ? geometry.snapshot->instances : geometry.instances;
    for (const auto& instance : instances) {
        const auto& mesh =
            instance.meshKey == 0 ? geometry.primary : geometry.additional.at(instance.meshKey - 1).asset;
        triangles += mesh.indices.size() / 3;
        if (mesh.hasSkin) skinned += mesh.vertices.size();
        for (const auto& primitive : mesh.primitives)
            if (mesh.materials[primitive.materialIndex].alphaMode == AssetAlphaMode::Blend &&
                !opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex]))
                transparent += primitive.indexCount / 3;
    }
    json << "  \"outlineProjectionLayoutVersion\": " << PackedOutlineProjectionRecord::kLayoutVersion << ",\n"
         << "  \"snapshotRasterizationSamples\": " << (raster.multisampling ? static_cast<unsigned>(raster.multisampling->samples()) : 1U) << ",\n"
         << "  \"snapshotMultisampleBytes\": "
         << (raster.multisampling ? raster.multisampling->byteSize() : 0) << ",\n"
         << "  \"snapshotMultisampleAllocatedBytes\": "
         << (raster.multisampling ? raster.multisampling->allocatedByteSize() : 0) << ",\n"
         << "  \"snapshotMultisampleReusedBytes\": "
         << (raster.multisampling ? raster.multisampling->reusedByteSize() : 0) << ",\n"
         << "  \"outlineMaskSamples\": " << raster.samples << ",\n"
         << "  \"outlineProjectionBytes\": " << (raster.outline ? raster.outline->buffer().size : 0) << ",\n"
         << "  \"outlineProjectionMaterials\": " << (raster.outline ? raster.outline->recordCount() : 0)
         << ",\n"
         << "  \"outlineProjectionCoordinates\": " << (raster.outline ? raster.outline->coordinateCount() : 0)
         << ",\n"
         << "  \"instanceDataLayoutVersion\": " << SceneInstanceGpuData::kLayoutVersion << ",\n"
         << "  \"cascadeProjectionLayoutVersion\": 2,\n"
         << "  \"cascadeCasterDistance\": " << raster.shadowDistance << ",\n"
         << "  \"cascadeSplitDistances\": " << nlohmann::json(raster.cascadeSplits).dump() << ",\n"
         << "  \"cameraUniformBytes\": " << raster.uniformBytes << ",\n"
         << "  \"uniformBlockBytes\": " << nlohmann::json(raster.uniformBlockBytes).dump() << ",\n"
         << "  \"referenceCameraPrograms\": " << (raster.referencePrepared ? "true" : "false") << ",\n"
         << "  \"referenceCameraEnabled\": " << (raster.referenceEnabled ? "true" : "false") << ",\n"
         << "  \"referenceCameraLayoutVersion\": 1,\n"
         << "  \"referenceCameraConservativeRetention\": " << (raster.retain ? "true" : "false") << ",\n"
         << "  \"unlitFrameLayoutVersion\": 1,\n"
         << "  \"viewFogEnabled\": " << (raster.fogEnabled ? "true" : "false") << ",\n"
         << "  \"viewFogAnalyticEnabled\": " << (raster.fogEnabled && raster.fog.analytic ? "true" : "false")
         << ",\n"
         << "  \"viewFogGeneratedHeightEnabled\": "
         << (raster.fogEnabled && raster.fog.generatedHeightVolume ? "true" : "false") << ",\n"
         << "  \"viewFogGeneratedHeightDimensions\": "
         << (raster.fogEnabled && raster.fog.generatedHeightVolume
                 ? nlohmann::json(raster.fog.generatedHeightVolume->dimensions).dump()
                 : "null")
         << ",\n"
         << "  \"viewFogGeneratedHeightFarViewDepth\": "
         << (raster.fogEnabled && raster.fog.generatedHeightVolume
                 ? nlohmann::json(raster.fog.generatedHeightVolume->farViewDepth).dump()
                 : "null")
         << ",\n"
         << "  \"viewFogFrameBytes\": " << sizeof(PackedViewFogFrame) << ",\n"
         << "  \"viewFogMatch\": \"" << fogViewMatchName(raster.fogMatch) << "\",\n"
         << "  \"viewFogFrameLayoutVersion\": " << PackedViewFogFrame::layoutVersion << ",\n"
         << "  \"objectShadowLayoutVersion\": " << ObjectShadowGpuHeader::kLayoutVersion << ",\n"
         << "  \"objectShadowPrepared\": " << (raster.objectShadow ? "true" : "false") << ",\n"
         << "  \"objectShadowExactDepthBias\": " << (raster.exactBias ? "true" : "false") << ",\n"
         << "  \"objectShadowPages\": "
         << (geometry.snapshot ? geometry.snapshot->objectShadowPages.size() : 0) << ",\n"
         << "  \"objectShadowDepthBytes\": " << raster.atlasDepthBytes << ",\n"
         << "  \"materialTextureBindingLayoutVersion\": " << materials.layoutVersion << ",\n"
         << "  \"sharedMaterialTextureSlots\": " << SceneMaterialTable::sharedSlots << ",\n"
         << "  \"lightBufferLayoutVersion\": " << RenderLightGpu::kLayoutVersion << ",\n"
         << "  \"faceSdfTextures\": " << materials.table.faceSdfCount() << ",\n"
         << "  \"showcasePlatformPrepared\": " << (raster.platform ? "true" : "false") << ",\n"
         << "  \"sceneTriangles\": " << triangles << ",\n"
         << "  \"skinnedVertices\": " << skinned << ",\n"
         << "  \"transparentTriangles\": " << transparent << ",\n"
         << "  \"jointCapacity\": " << stats.joints << ",\n"
         << "  \"vertexCapacity\": " << stats.vertexCapacity << ",\n";
}

void appendLoad(std::ostream& json, const SceneDiagnostics::Geometry& geometry,
                const SceneDiagnostics::Materials& materials) {
    const auto textureStats = materials.table.initialized() ? materials.table.cache().statistics()
                                                            : SampledTextureCacheStatistics{};
    const auto payloadStats = materials.pool ? materials.pool->statistics() : ImmutableBytePoolStatistics{};
    json << "  \"materialPixelPayloads\": {\"livePayloads\": " << payloadStats.livePayloads
         << ", \"decodedBytes\": " << payloadStats.decodedBytes
         << ", \"storedBytes\": " << payloadStats.storedBytes << "},\n";
    auto sourcePixelBytes = SceneDiagnostics::materialSourcePixelBytes(geometry.primary);
    for (const auto& resource : geometry.additional)
        sourcePixelBytes += SceneDiagnostics::materialSourcePixelBytes(resource.asset);
    json << "  \"materialTextureCache\": {\"requests\": " << textureStats.requests
         << ", \"hits\": " << textureStats.hits << ", \"uniqueTextures\": " << textureStats.uniqueTextures
         << ", \"requestedBytes\": " << textureStats.requestedBytes
         << ", \"residentBytes\": " << textureStats.residentBytes
         << ", \"retainedPixelBytes\": " << textureStats.retainedPixelBytes
         << ", \"releasedIdentityBytes\": " << textureStats.releasedIdentityBytes
         << ", \"referencedPixelBytes\": " << textureStats.referencedPixelBytes
         << ", \"retainedIdentityStorageBytes\": " << textureStats.retainedIdentityStorageBytes
         << ", \"releasedIdentityStorageBytes\": " << textureStats.releasedIdentityStorageBytes
         << ", \"channelSavedBytes\": " << textureStats.channelSavedBytes
         << ", \"compactedTextures\": " << textureStats.compactedTextures << ", \"sealed\": "
         << (materials.table.initialized() && materials.table.cache().sealed() ? "true" : "false")
         << ", \"hashedPixelBytes\": " << textureStats.hashedPixelBytes
         << ", \"copiedPixelBytes\": " << textureStats.copiedPixelBytes
         << ", \"transferredPixelBytes\": " << textureStats.transferredPixelBytes
         << ", \"discardedPixelBytes\": " << textureStats.discardedPixelBytes
         << ", \"hashMs\": " << textureStats.hashMs << ", \"matchMs\": " << textureStats.matchMs
         << ", \"mipMs\": " << textureStats.mipMs << ", \"uploadMs\": " << textureStats.uploadMs << "},\n";
    json << "  \"sceneLoad\": {\"cpuPrepareMs\": " << materials.timings.cpuPrepareMs
         << ", \"meshUploadMs\": " << materials.timings.meshUploadMs
         << ", \"materialUploadMs\": " << materials.timings.materialUploadMs
         << ", \"sharedTexturesMs\": " << materials.timings.sharedTexturesMs
         << ", \"buffersMs\": " << materials.timings.buffersMs
         << ", \"skinningMs\": " << materials.timings.skinningMs
         << ", \"descriptorsMs\": " << materials.timings.descriptorsMs
         << ", \"pipelinesMs\": " << materials.timings.pipelinesMs
         << ", \"decodedMaterialPixelBytes\": " << materials.decodedBytes
         << ", \"remainingMaterialPixelBytes\": " << sourcePixelBytes << "},\n";
}
} // namespace

void SceneDiagnostics::appendCaptureManifestFields(std::ostream& json, const Geometry& geometry,
                                                   const Lighting& lighting, const GeometryStats& stats,
                                                   const Frame& frame, const Reflection& reflection,
                                                   const Raster& raster, const Materials& materials,
                                                   std::size_t animationIndex) {
    const std::string animationName = geometry.primary.animations.empty()
                                          ? std::string()
                                          : geometry.primary.animations[animationIndex].name;
    appendLighting(json, lighting, frame, geometry);
    appendPreparation(json, stats, frame);
    appendReflection(json, reflection, frame);
    appendPipelines(json, frame);
    appendMaterialOverrides(json, geometry);
    appendRaster(json, raster, geometry, materials, stats);
    appendLoad(json, geometry, materials);
    json << "  \"animationIndex\": " << animationIndex << ",\n"
         << "  \"animation\": " << std::quoted(animationName) << ",\n";
}

} // namespace azurerender
