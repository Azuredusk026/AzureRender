#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "render/ScreenReflectionGpu.hpp"
#include "render/ReflectionReprojection.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/CameraProjection.hpp"
#include "render/CascadedShadow.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/IrradianceResource.hpp"
#include "render/RenderMath.hpp"
#include "render/ViewFogGpu.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "render/sky/SkyLayerUniform.hpp"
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
        data_.surface.referenceCamera = data_.view.settings->cameraView
                                            ? resolveReferenceCamera(*data_.view.settings->cameraView)
                                            : std::nullopt;
        auto& camera = data_.view.staticCamera;
        camera = {};
        camera.referenceCamera.control[2] = 0;
        if (data_.surface.referenceCamera) {
            if (!data_.surface.referenceCameraPrepared)
                throw std::invalid_argument("Depth view requires a prepared reference camera");
            camera.referenceCamera = referenceRasterProjectionParameters(*data_.surface.referenceCamera);
        }
        const auto forward = normalize(subtract(data_.view.cameraTarget, data_.view.cameraPosition));
        camera.view.cameraPosition = {data_.view.cameraPosition[0], data_.view.cameraPosition[1],
                                      data_.view.cameraPosition[2], 1.F};
        camera.view.cameraForward = {forward[0], forward[1], forward[2], 0.F};
        camera.view.cameraRight = {view[0], view[4], view[8], 0};
        camera.view.cameraUp = {view[1], view[5], view[9], 0};
        camera.view.clipViewport = {data_.view.settings->cameraNear, data_.view.settings->cameraFar,
                                    float(frame.swapchainWidth), float(frame.swapchainHeight)};
        camera.view.worldToClip = multiply(projection, view);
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
    ShadowFeature::CascadeScale cascades;
    if (data_.view.features.shadows) {
        cascades = features_.shadows.fitCascades(
            {cameraForward, cameraRight, cameraUp, worldUp, aspect, halfFovTangent}, lightDirection);
    }

    auto& uniform = data_.view.staticCamera;
    uniform = {};
    data_.surface.referenceCamera =
        settings.cameraView ? resolveReferenceCamera(*settings.cameraView) : std::nullopt;
    uniform.referenceCamera.control[2] = 0;
    if (data_.surface.referenceCamera) {
        if (!data_.surface.referenceCameraPrepared)
            throw std::invalid_argument(
                "Reference camera requires project reference programs prepared before scene loading");
        if (settings.antiAliasing == 3)
            throw std::invalid_argument("Reference camera requires a spatial anti-aliasing mode; temporal "
                                        "reference motion is not prepared");
        if (settings.screenSpaceReflection.enabled || data_.lighting.fog)
            throw std::invalid_argument("Reference camera screen-space reflection and view-fog projection "
                                        "require separate qualification");
        if (SceneReferenceDepthPass::active(data_.surface.referenceCamera).depth &&
            (!data_.surface.referencePass.ready() || data_.view.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT ||
             settings.antiAliasing == 4))
            throw std::invalid_argument(
                "Scene reference depth requires prepared single-sample spatial attachments");
        if (SceneReferenceDepthPass::active(data_.surface.referenceCamera).visibility &&
            !data_.surface.referencePass.targets().visibilityInputs())
            throw std::invalid_argument("Scene reference visibility inputs must be prepared before scene loading");
        if (SceneReferenceDepthPass::active(data_.surface.referenceCamera).objects &&
            !data_.surface.referencePass.hasObjects())
            throw std::invalid_argument("Scene reference object visibility must be prepared before scene loading");
        uniform.referenceCamera = referenceRasterProjectionParameters(*data_.surface.referenceCamera);
        uniform.referenceCamera.control[3] =
            SceneReferenceDepthPass::active(data_.surface.referenceCamera).objects ? 1U : 0U;
    }
    // The actual view rotation is independent of sky projection scale.
    uniform.view.cameraRight = {data_.view.viewMatrix[0], data_.view.viewMatrix[4], data_.view.viewMatrix[8],
                                data_.view.samplingJitter[0]};
    uniform.view.cameraUp = {data_.view.viewMatrix[1], data_.view.viewMatrix[5], data_.view.viewMatrix[9],
                             data_.view.samplingJitter[1]};
    const auto& reflection = settings.screenSpaceReflection;
    const bool reflectionActive =
        screenSpaceReflectionActive(reflection, settings.sceneLightingEnabled, data_.view.qaIsolationMode,
                                    !(data_.view.qaEffectMode == 5 && !data_.view.qaEffectEnabled));
    const bool reflectionComputed =
        data_.reflection.screenReflectionPrepared() && reflection.algorithm == data_.reflection.algorithmRequest &&
        (!data_.reflection.projectedReflections ||
         (data_.view.samplingProjectionMatrix[11] == -1 && data_.view.samplingProjectionMatrix[15] == 0 &&
          data_.view.samplingProjectionMatrix[10] < -1 && data_.view.samplingProjectionMatrix[14] < 0));
    uniform.view.worldToClip = multiply(data_.view.samplingProjectionMatrix, data_.view.viewMatrix);
    uniform.ssr.screenReflectionTrace = {reflectionActive ? (reflectionComputed ? 2.F : 1.F) : 0.F,
                                         reflection.maxDistance, reflection.thickness, reflection.normalBias};
    uniform.ssr.screenReflectionQuality = {float(reflection.maxSteps), reflection.maxRoughness, reflection.edgeFade,
                                           reflection.strength};
    uniform.lighting.cascadeDepthRanges = cascades.depthRanges;
    uniform.lighting.cascadeWorldDiameters = cascades.worldDiameters;
    validateUnlitEffectFrame(settings.unlitEffects);
    uniform.surface.unlitGrade = {settings.unlitEffects.exposureGain, settings.unlitEffects.saturation, 0, 0};
    uniform.surface.unlitColorGain = {settings.unlitEffects.colorGain[0], settings.unlitEffects.colorGain[1],
                                      settings.unlitEffects.colorGain[2], 0};
    const float skyScale =
        settings.cameraView && settings.cameraView->projection == CameraProjectionKind::Orthographic
            ? 0.F
            : halfFovTangent;
    uniform.sky.skyRight = {cameraRight[0] * skyScale * aspect, cameraRight[1] * skyScale * aspect,
                            cameraRight[2] * skyScale * aspect, 0};
    uniform.sky.skyUp = {cameraUp[0] * skyScale, cameraUp[1] * skyScale, cameraUp[2] * skyScale, 0};
    // skyParameters.w also selects the native mesh shadow filter. Use the
    // spare forward component for the studio backdrop, independently of it.
    uniform.sky.skyForward = {cameraForward[0], cameraForward[1], cameraForward[2],
                              localLighting_ && settings.showcasePreset != 0 ? 1.F : 0.F};
    if (settings.cameraView) {
        const auto shift =
            cameraProjectionRayOffset(*settings.cameraView, cameraRight, cameraUp, skyScale * aspect, skyScale);
        for (unsigned axis = 0; axis < 3; ++axis)
            uniform.sky.skyForward[axis] += shift[axis];
    }
    uniform.sky.skyColor = {settings.sky.color[0], settings.sky.color[1], settings.sky.color[2], 1};
    if (settings.sky.mode == SkyMode::Procedural && skyScale > 0.F)
        writeSkyLayer(frame.sceneSnapshot ? *frame.sceneSnapshot : data_.view.scene, uniform.sky.skyRight,
                      uniform.sky.skyUp, uniform.sky.skyColor, uniform.skyDetail,
                      frame.simulationPresentationSeconds.value_or(frame.timeSeconds), frame.skyDetailTier);
    uniform.sky.skyParameters = {static_cast<float>(settings.sky.mode), settings.sky.intensity,
                                 settings.sky.rotationDegrees * kPi / 180.F,
                                 settings.characterPresentation.showcaseBackdrop ? 1.F : 0.F};
    uniform.lighting.clusterLighting = {settings.sceneLightingEnabled ? 1.F : 0.F, settings.sky.intensity,
                                        settings.sky.rotationDegrees * kPi / 180.F,
                                        float(settings.environmentSpecularModel)};
    uniform.view.cameraPosition = {
        data_.view.cameraPosition[0],
        data_.view.cameraPosition[1],
        data_.view.cameraPosition[2],
        1.0F,
    };
    uniform.view.cameraForward = {
        cameraForward[0],
        cameraForward[1],
        cameraForward[2],
        0.0F,
    };
    data_.reflection.shadingActive[data_.view.currentFrame] = reflectionActive;
    data_.reflection.active[data_.view.currentFrame] = reflectionActive && reflectionComputed;
    data_.surface.singlePassOpaqueActive =
        data_.surface.singlePassOpaquePrepared && data_.bindings.graphics.view().resolve != VK_NULL_HANDLE &&
        settings.sceneLightingEnabled && !data_.surface.referenceCamera && !data_.view.gizmoActive &&
        data_.view.selectedPrimitiveIndex < 0 && data_.view.qaIsolationMode == 0 && data_.view.qaEffectMode == 0 &&
        (!reflectionActive || reflectionComputed);
    data_.surface.opaqueRadianceActive = !data_.surface.singlePassOpaqueActive && data_.surface.opaqueRadiance &&
                                         data_.reflection.active[data_.view.currentFrame] &&
                                         !data_.surface.referenceCamera && !data_.view.gizmoActive &&
                                         data_.view.qaIsolationMode == 0 && data_.view.qaEffectMode == 0 &&
                                         std::any_of(data_.bindings.sampling.opaqueRadiance().begin(),
                                                     data_.bindings.sampling.opaqueRadiance().end(),
                                                     [](VkPipeline p) { return p != VK_NULL_HANDLE; });
    data_.reflection.settings[data_.view.currentFrame] = reflection;
    auto& traceView = data_.reflection.views[data_.view.currentFrame];
    traceView.projection = data_.view.samplingProjectionMatrix;
    traceView.worldToClip = uniform.view.worldToClip;
    for (unsigned axis = 0; axis < 3; ++axis) {
        traceView.position[axis] = uniform.view.cameraPosition[axis];
        traceView.right[axis] = uniform.view.cameraRight[axis];
        traceView.up[axis] = uniform.view.cameraUp[axis];
        traceView.forward[axis] = uniform.view.cameraForward[axis];
    }
    uniform.lighting.clusterGrid = {
        static_cast<float>(mesh::kClusterGridX),
        static_cast<float>(mesh::kClusterGridY),
        static_cast<float>(mesh::kClusterGridZ),
        static_cast<float>(data_.lighting.frameLights.lights().size()),
    };
    uniform.view.clipViewport = {
        settings.cameraNear,
        settings.cameraFar,
        static_cast<float>(std::max(frame.swapchainWidth, 1U)),
        static_cast<float>(std::max(frame.swapchainHeight, 1U)),
    };
    uniform.lighting.cascadeSplits = {
        data_.shadows.cascadeSplits[0],
        data_.shadows.cascadeSplits[1],
        data_.shadows.cascadeSplits[2],
        data_.shadows.cascadeSplits[3],
    };
    uniform.surface.renderingParameters = {
        settings.outline.silhouetteWidthPixels * (settings.antiAliasing == 2 ? 2.F : 1.F),
        settings.stylizedLightingEnabled ? settings.styleMaskStrength : 0.0F,
        settings.stylizedLightingEnabled ? settings.diffuseBandThreshold : -1.0F,
        mainShadowKernelParameter(data_.shadows.filter, settings.shadow.maximumFilterRadiusTexels),
    };
    constexpr std::array<std::array<float, 4>, 5> kShowcasePresets = {{
        {0.0F, 1.08F, 0.24F, 0.18F},
        {1.0F, 1.08F, 0.26F, 0.10F},
        {2.0F, 0.95F, 0.08F, 0.05F},
        {3.0F, 0.48F, 0.04F, 0.85F},
        {4.0F, 0.18F, 0.02F, 0.08F},
    }};
    uniform.surface.showcaseParameters =
        kShowcasePresets[std::min<std::size_t>(settings.showcasePreset, kShowcasePresets.size() - 1)];
    uniform.surface.qaParameters = {
        static_cast<float>(data_.view.qaIsolationMode),
        static_cast<float>(data_.view.qaEffectMode),
        data_.view.qaEffectEnabled ? 1.0F : 0.0F,
        data_.view.qaHarnessEnabled ? 1.0F : 0.0F,
    };
    data_.view.frameCharacterLight = mainCharacterLight && mainCharacterLight != mainSceneLight
                                         ? scaleVector(mainCharacterLight->shape.direction, -1.F)
                                         : lightDirection;
    uniform.face.faceLightDirection = {0, 0, -1, 0};
    uniform.face.faceSdfParameters = {
        data_.inventory.faceSdfPrepared && settings.faceSdf.enabled ? 1.0F : 0.0F,
        settings.faceSdf.threshold,
        settings.faceSdf.softness,
        settings.faceSdf.mirrorHorizontal ? 1.0F : 0.0F,
    };
    uniform.face.faceSdfShadowColor = settings.faceSdf.shadowColor;
    uniform.lighting.mainLightDirection = {lightDirection[0], lightDirection[1], lightDirection[2],
                                           (frame.qaLightScan || mainSceneLight) ? 1.0F : 0.0F};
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
    const auto& depthSource = data_.surface.overlaySceneDepth.at(data_.view.currentFrame);
    const bool depthAvailable = reflectionActive && reflectionComputed && depthSource.view != VK_NULL_HANDLE &&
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
