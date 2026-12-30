#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/CameraProjection.hpp"
#include "render/CascadedShadow.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/IrradianceResource.hpp"
#include "render/RenderMath.hpp"
#include "render/ViewFogGpu.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "scene/DirectionalLightSelection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace azurerender {
std::uint64_t mesh::MeshLighting::stableSceneLightId(std::string_view id) {
    std::uint64_t result = 1469598103934665603ULL;
    for (const unsigned char value : id) {
        result ^= value;
        result *= 1099511628211ULL;
    }
    return result;
}

using namespace internal;

const mesh::GridVariant* mesh::MeshFrameBuilder::updateIrradianceVariant(std::size_t frame) {
    if (data_.lighting.irradianceVariants.empty()) return nullptr;
    const auto index = data_.view.scene.irradianceVolume.select([&](const std::string& id) {
        return std::any_of(data_.view.scene.nodes.begin(), data_.view.scene.nodes.end(),
                           [&](const auto& node) { return node.id == id && node.visible; });
    });
    if (data_.lighting.activeIrradianceVariant != index) {
        if (data_.lighting.activeIrradianceVariant) ++data_.view.temporalSceneGeneration;
        data_.lighting.activeIrradianceVariant = index;
        const auto& variants = data_.view.scene.irradianceVolume.variants;
        RuntimeDiagnostics::instance().info(
            "render", "Irradiance selection: " +
                          (index == variants.size() ? std::string("environment") : variants[index].activationNode));
    }
    if (index == data_.lighting.irradianceVariants.size()) return nullptr;
    const auto& grid = data_.lighting.irradianceVariants.at(index);
    // Frame acquisition retires this slot before its mapped storage can change.
    auto& resident = data_.lighting.selections.at(frame);
    if (resident != index) {
        auto& buffer = data_.lighting.grids.at(frame);
        const auto bytes = grid.rows.size() * sizeof(grid.rows[0]);
        std::memcpy(buffer.mapped, grid.rows.data(), bytes);
        data_.device.allocator->flush(buffer, 0, bytes);
        resident = index;
    }
    return &grid;
}

void mesh::MeshFrameBuilder::buildUniformValues(const SceneFrameData& frame) {
    data_.geometry.animationFrames = frame.animations;

    const Vector3 center = {
        data_.view.footPivot[0],
        (data_.inventory.meshes.front().boundsMin[1] + data_.inventory.meshes.front().boundsMax[1]) * 0.5F,
        data_.view.footPivot[2],
    };
    const float largestExtent = std::max({
        data_.inventory.meshes.front().boundsMax[0] - data_.inventory.meshes.front().boundsMin[0],
        data_.inventory.meshes.front().boundsMax[1] - data_.inventory.meshes.front().boundsMin[1],
        data_.inventory.meshes.front().boundsMax[2] - data_.inventory.meshes.front().boundsMin[2],
    });
    const float fitScale = largestExtent > 0.0F ? 2.5F / largestExtent : 1.0F;
    const Matrix4 model =
        multiply(rotationY(data_.view.rotationAngle),
                 multiply(uniformScale(fitScale), translation(-center[0], -center[1], -center[2])));
    data_.view.currentModel = data_.view.worldCoordinates ? scene::identityMatrix() : model;
    const Matrix4 view = characterView(*data_.view.settings, data_.view.cameraPosition, data_.view.cameraTarget);
    data_.view.viewMatrix = view;
    const float aspect = frame.projectionAspect();
    constexpr float kPi = 3.14159265358979323846F;
    Matrix4 projection = characterProjection(*data_.view.settings, aspect);
    data_.view.projectionMatrix = projection;
    data_.geometry.viewFrustum = scene::extractFrustumPlanes(multiply(projection, view));
    if (!std::isfinite(frame.timeSeconds) || std::abs(frame.timeSeconds) > std::numeric_limits<float>::max())
        throw std::invalid_argument("Invalid unlit presentation time");
    if (data_.view.features.depthOnly) {
        data_.view.samplingProjectionMatrix = projection;
        data_.view.samplingJitter = {};
        buildView(frame, normalize(subtract(data_.view.cameraTarget, data_.view.cameraPosition)));
        return;
    }
    if (data_.lighting.fog) {
        const auto camera = data_.view.cameraView();
        const auto& activation = data_.view.scene.viewFog.activationNode;
        const bool visible = activation.empty() ||
                             std::any_of(data_.view.scene.nodes.begin(), data_.view.scene.nodes.end(),
                                         [&](const auto& node) { return node.id == activation && node.visible; });
        data_.lighting.fog->update(frame.currentFrame, camera, {frame.swapchainWidth, frame.swapchainHeight},
                                   aspect, visible);
    }
    const auto* activeGrid = updateIrradianceVariant(frame.currentFrame);
    features_.geometry.prepareTemporalFrame(frame);
    updateClusteredLighting(view, projection);
    const RenderSettings& settings = *data_.view.settings;
    Vector3 lightDirection =
        settings.showcasePreset == 1 ? normalize({0.62F, 0.68F, 0.38F}) : normalize({0.48F, 0.82F, 0.32F});
    const auto* mainSceneLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(data_.view.scene.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    const auto* mainCharacterLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(data_.view.scene.lights, scene::DirectionalLightReceiver::Characters)
            : nullptr;
    if (mainSceneLight) lightDirection = scaleVector(mainSceneLight->shape.direction, -1.F);
    if (frame.qaLightScan && !mainSceneLight) {
        const float angle = 2.0F * kPi * static_cast<float>(frame.capturedFrames % 120) / 119.0F;
        const auto initial = lightDirection;
        lightDirection = {std::cos(angle) * initial[0] - std::sin(angle) * initial[2], initial[1],
                          std::sin(angle) * initial[0] + std::cos(angle) * initial[2]};
    }
    const Vector3 cameraForward = normalize(subtract(data_.view.cameraTarget, data_.view.cameraPosition));
    const Vector3 worldUp = settings.cameraView ? settings.cameraView->up : Vector3{0.0F, 1.0F, 0.0F};
    const Vector3 cameraRight = normalize(cross(cameraForward, worldUp));
    const Vector3 cameraUp = normalize(cross(cameraRight, cameraForward));
    const float halfFovTangent = 1.0F / std::abs(projection[5]);
    const mesh::CameraBasis cameraBasis{cameraForward, cameraRight, cameraUp, worldUp, aspect, halfFovTangent};
    ShadowFeature::CascadeScale cascades;
    if (data_.view.features.shadows) {
        cascades = features_.shadows.fitCascades(cameraBasis, lightDirection);
    }

    buildView(frame, cameraForward);
    auto& uniform = data_.view.staticCamera;
    uniform.lighting.cascadeDepthRanges = cascades.depthRanges;
    uniform.lighting.cascadeWorldDiameters = cascades.worldDiameters;
    buildSky(frame, cameraBasis);
    uniform.lighting.clusterLighting = {settings.sceneLightingEnabled ? 1.F : 0.F, settings.sky.intensity,
                                        settings.sky.rotationDegrees * kPi / 180.F,
                                        float(settings.environmentSpecularModel)};
    uniform.lighting.clusterGrid = {
        static_cast<float>(mesh::kClusterGridX),
        static_cast<float>(mesh::kClusterGridY),
        static_cast<float>(mesh::kClusterGridZ),
        static_cast<float>(data_.lighting.frameLights.lights().size()),
    };
    uniform.lighting.cascadeSplits = {
        data_.shadows.cascadeSplits[0],
        data_.shadows.cascadeSplits[1],
        data_.shadows.cascadeSplits[2],
        data_.shadows.cascadeSplits[3],
    };
    data_.view.frameCharacterLight = mainCharacterLight && mainCharacterLight != mainSceneLight
                                         ? scaleVector(mainCharacterLight->shape.direction, -1.F)
                                         : lightDirection;
    uniform.lighting.mainLightDirection = {lightDirection[0], lightDirection[1], lightDirection[2],
                                           (frame.qaLightScan || mainSceneLight) ? 1.0F : 0.0F};
    auto& radiance = data_.view.surfaceRadiance;
    for (unsigned i = 0; i < radiance.size(); ++i)
        radiance[i] = mainSceneLight ? mainSceneLight->color[i] * mainSceneLight->intensity : 0.F;
    const auto& npr = settings.nprLighting;
    uniform.lighting.nprDirectionBias = {npr.ambientDirection[0], npr.ambientDirection[1], npr.ambientDirection[2],
                                         npr.directionBias};
    uniform.lighting.nprGainFloor = {npr.directionGain, npr.directionFloor, npr.shadowOverride,
                                     npr.useSceneIrradiance ? 1.F : 0.F};
    uniform.lighting.nprAmbientColor = {npr.ambientColor[0], npr.ambientColor[1], npr.ambientColor[2],
                                        npr.indoorMix};
    uniform.lighting.nprComposition = {npr.outdoorGain, npr.shadowAmbientGain, npr.litAmbientMix, npr.mainColorMix};
    uniform.lighting.nprMainRadiance = {1, 1, 1, 0};
    uniform.lighting.nprLightingParameters = {npr.enabled && settings.sceneLightingEnabled ? 1.F : 0.F, -1,
                                              npr.ambientWeight, npr.specularFloor};
    if (mainCharacterLight) {
        const auto id = mesh::MeshLighting::stableSceneLightId(mainCharacterLight->id);
        const auto& lights = data_.lighting.frameLights.lights();
        for (std::size_t index = 0; index < lights.size(); ++index)
            if (lights[index].stableId == id) {
                uniform.lighting.nprLightingParameters[1] = static_cast<float>(index);
                if (lights[index].shape.receivers.characters)
                    uniform.lighting.nprMainRadiance = {lights[index].color[0], lights[index].color[1],
                                                        lights[index].color[2], lights[index].intensity};
                break;
            }
    }
    const auto& probe = data_.view.scene.reflectionProbe;
    const auto probeLod = probe.lodMapping ? probe.lodMapping->shaderParameters() : std::array<float, 3>{};
    uniform.lighting.probeCenter = {probe.center[0], probe.center[1], probe.center[2], probeLod[0]};
    uniform.lighting.probeHalfExtents = {probe.halfExtents[0], probe.halfExtents[1], probe.halfExtents[2],
                                         probeLod[1]};
    const auto projectionOrigin = probe.projectionOrigin.value_or(probe.capturePosition);
    uniform.lighting.probeCapture = {projectionOrigin[0], projectionOrigin[1], projectionOrigin[2], probeLod[2]};
    uniform.lighting.probeParameters = {!probe.texture.empty() ? 1.F : 0.F, probe.intensity, probe.blendDistance,
                                        probe.boxProjection ? 1.F : 0.F};
    const auto& gi = data_.view.scene.irradianceVolume;
    const auto& origin = activeGrid ? activeGrid->origin : data_.lighting.irradianceVolume.origin;
    uniform.lighting.irradianceOriginSpacing = {origin[0], origin[1], origin[2],
                                                activeGrid ? activeGrid->spacing
                                                           : data_.lighting.irradianceVolume.spacing};
    const auto& irradianceDimensions = activeGrid ? activeGrid->dimensions
                                       : data_.lighting.irradianceClipmapActive
                                           ? data_.lighting.irradianceClipmapDimensions
                                           : data_.lighting.irradianceVolume.dimensions;
    uniform.lighting.irradianceDimensionsEnabled = {
        float(irradianceDimensions[0]), float(irradianceDimensions[1]), float(irradianceDimensions[2]),
        float(irradianceGridQueryFlags(
            gi.sampling.enabledFlags(gi.enabled && (activeGrid || data_.lighting.irradianceClipmap ||
                                                    !data_.lighting.irradianceVolume.cells.empty())),
            activeGrid ? activeGrid->basis : data_.lighting.irradianceVolume.basis))};
    uniform.lighting.irradianceParameters = {gi.intensity, gi.sampling.normalOffset, gi.sampling.jitterAmplitude,
                                             gi.sampling.phase};
    if (data_.view.features.reflections) features_.reflections.prepareTrace();
    features_.surfaces.prepareMaterialParameters();
    const auto& depthSource = data_.surface.overlaySceneDepth.at(data_.view.currentFrame);
    const bool depthAvailable = data_.reflection.active[data_.view.currentFrame] &&
                                depthSource.view != VK_NULL_HANDLE &&
                                depthSource.image.width == frame.swapchainWidth &&
                                depthSource.image.height == frame.swapchainHeight;
    const bool lit = data_.view.settings && data_.view.settings->sceneLightingEnabled &&
                     data_.view.settings->nprLighting.enabled;
    data_.bindings.sampling.beginFrame(
        data_.view.currentFrame, depthAvailable,
        {uniform.lighting.clusterLighting[0], uniform.surface.qaParameters[0], uniform.surface.qaParameters[1],
         uniform.surface.qaParameters[2], uniform.ssr.screenReflectionTrace[0]},
        lit, data_.surface.opaqueRadianceActive, data_.view.qaIsolationMode, data_.view.qaEffectMode);
}

void mesh::MeshFrameBuilder::updateClusteredLighting(const Matrix4& view, const Matrix4& projection) {
    std::vector<RenderLight> lights;
    lights.reserve(data_.view.scene.lights.size());
    const auto* mainSceneLight =
        data_.view.settings->sceneLightingEnabled
            ? scene::primaryDirectionalLight(data_.view.scene.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    for (const scene::SceneLightDesc& source : data_.view.scene.lights) {
        if (!source.enabled) {
            continue;
        }
        const Vector3 viewPosition = transformPosition(view, source.position);
        const float depth = -viewPosition[2];
        if (source.shape.type != LightKind::Directional &&
            !source.shape.characterResponse.isProjectedColorBlend() &&
            (depth + source.radius < data_.view.settings->cameraNear || source.radius <= 0.0F)) {
            continue;
        }
        const float clipX = projection[0] * viewPosition[0] + projection[4] * viewPosition[1] +
                            projection[8] * viewPosition[2] + projection[12];
        const float clipY = projection[1] * viewPosition[0] + projection[5] * viewPosition[1] +
                            projection[9] * viewPosition[2] + projection[13];
        const float clipW = projection[3] * viewPosition[0] + projection[7] * viewPosition[1] +
                            projection[11] * viewPosition[2] + projection[15];
        RenderLight light{};
        light.stableId = mesh::MeshLighting::stableSceneLightId(source.id);
        light.position[0] = source.position[0];
        light.position[1] = source.position[1];
        light.position[2] = source.position[2];
        light.clusterPosition[0] = std::abs(clipW) > 1e-6F ? clipX / clipW : 0;
        light.clusterPosition[1] = std::abs(clipW) > 1e-6F ? clipY / clipW : 0;
        light.clusterPosition[2] = depth;
        light.viewSpaceBounds = true;
        light.viewPosition = {viewPosition[0], viewPosition[1], depth};
        for (std::size_t channel = 0; channel < 3; ++channel) {
            light.color[channel] = source.color[channel];
        }
        light.intensity = source.intensity;
        light.radius = source.radius;
        light.shape = source.shape;
        if (source.shape.receivers.surfaces && !source.shape.receivers.characters)
            light.clusterBox = clusterInfluenceBox(source.shape.influenceBox, view);
        light.rasterShadowCaster = mainSceneLight == &source;
        lights.push_back(light);
    }
    data_.lighting.frameLights.setLights(std::move(lights), mesh::kMaxSceneLights);
    const bool orthographic = data_.view.settings->cameraView &&
                              data_.view.settings->cameraView->projection == CameraProjectionKind::Orthographic;
    const ClusterGridDesc gridDesc{
        mesh::kClusterGridX,
        mesh::kClusterGridY,
        mesh::kClusterGridZ,
        data_.view.settings->cameraNear,
        data_.view.settings->cameraFar,
        projection[0],
        projection[5],
        orthographic,
        orthographic ? projection[12] : -projection[8],
        orthographic ? projection[13] : -projection[9],
    };
    if (!data_.lighting.clusteredLightGrid)
        data_.lighting.clusteredLightGrid = std::make_unique<ClusteredLightGrid>(gridDesc);
    else if (data_.lighting.clusteredLightGrid->desc() != gridDesc)
        data_.lighting.clusteredLightGrid->configure(gridDesc);
    auto& grid = *data_.lighting.clusteredLightGrid;
    grid.assign(data_.lighting.frameLights.lights());
    data_.lighting.frameLights.gpuData(data_.lighting.packedLights);
    const auto& receivers = grid.gpuReceiverData();
    if (!data_.lighting.clusteredLightingReported) {
        azurerender::RuntimeDiagnostics::instance().print(
            "render", "Clustered lighting: " + std::to_string(data_.lighting.frameLights.lights().size()) +
                          " lights, " + std::to_string(grid.referenceCount()) + " cluster references, " +
                          std::to_string(receivers.indices.size()) + " stored receiver indices");
        data_.lighting.clusteredLightingReported = true;
    }

    rhi::GpuBuffer& lightBuffer = data_.lighting.lightBuffers[data_.view.currentFrame];
    std::memset(lightBuffer.mapped, 0, static_cast<std::size_t>(lightBuffer.size));
    if (!data_.lighting.packedLights.empty()) {
        std::memcpy(lightBuffer.mapped, data_.lighting.packedLights.data(),
                    data_.lighting.packedLights.size() * sizeof(RenderLightGpu));
    }
    rhi::GpuBuffer& headerBuffer = data_.lighting.clusterHeaderBuffers[data_.view.currentFrame];
    rhi::GpuBuffer& indexBuffer = data_.lighting.clusterIndexBuffers[data_.view.currentFrame];
    using Header = ClusteredLightGrid::ReceiverData::Header;
    if (receivers.headers.size() > headerBuffer.size / sizeof(Header) ||
        receivers.indices.size() > indexBuffer.size / sizeof(std::uint32_t))
        throw std::runtime_error("Cluster receiver data exceeds buffer capacity");
    std::memcpy(headerBuffer.mapped, receivers.headers.data(), receivers.headers.size() * sizeof(Header));
    if (!receivers.indices.empty())
        std::memcpy(indexBuffer.mapped, receivers.indices.data(), receivers.indices.size() * sizeof(std::uint32_t));
}

} // namespace azurerender
