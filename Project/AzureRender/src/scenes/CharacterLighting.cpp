#include "scenes/CharacterSceneRenderer.hpp"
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

const mesh::GridVariant* CharacterSceneRenderer::updateIrradianceVariant(std::size_t frame) {
    if (lighting_.irradianceVariants.empty()) return nullptr;
    const auto index = view_.scene.irradianceVolume.select([&](const std::string& id) {
        return std::any_of(view_.scene.nodes.begin(), view_.scene.nodes.end(),
                           [&](const auto& node) { return node.id == id && node.visible; });
    });
    if (lighting_.activeIrradianceVariant != index) {
        if (lighting_.activeIrradianceVariant) ++view_.temporalSceneGeneration;
        lighting_.activeIrradianceVariant = index;
        const auto& variants = view_.scene.irradianceVolume.variants;
        RuntimeDiagnostics::instance().info(
            "render", "Irradiance selection: " + (index == variants.size() ? std::string("environment")
                                                                           : variants[index].activationNode));
    }
    if (index == lighting_.irradianceVariants.size()) return nullptr;
    const auto& grid = lighting_.irradianceVariants.at(index);
    // Frame acquisition retires this slot before its mapped storage can change.
    auto& resident = lighting_.selections.at(frame);
    if (resident != index) {
        auto& buffer = lighting_.grids.at(frame);
        const auto bytes = grid.rows.size() * sizeof(grid.rows[0]);
        std::memcpy(buffer.mapped, grid.rows.data(), bytes);
        device_.allocator->flush(buffer, 0, bytes);
        resident = index;
    }
    return &grid;
}

void CharacterSceneRenderer::updateUniformBuffer(const SceneFrameData& frame) {
    skin_.animationFrames = frame.animations;

    const Vector3 center = {
        view_.footPivot[0],
        (inventory_.meshes.front().boundsMin[1] + inventory_.meshes.front().boundsMax[1]) * 0.5F,
        view_.footPivot[2],
    };
    const float largestExtent = std::max({
        inventory_.meshes.front().boundsMax[0] - inventory_.meshes.front().boundsMin[0],
        inventory_.meshes.front().boundsMax[1] - inventory_.meshes.front().boundsMin[1],
        inventory_.meshes.front().boundsMax[2] - inventory_.meshes.front().boundsMin[2],
    });
    const float fitScale = largestExtent > 0.0F ? 2.5F / largestExtent : 1.0F;
    const Matrix4 model =
        multiply(rotationY(view_.rotationAngle),
                 multiply(uniformScale(fitScale), translation(-center[0], -center[1], -center[2])));
    view_.currentModel = view_.worldCoordinates ? scene::identityMatrix() : model;
    const Matrix4 view = characterView(*view_.settings, view_.cameraPosition, view_.cameraTarget);
    view_.viewMatrix = view;
    const float aspect = frame.projectionAspect();
    constexpr float kPi = 3.14159265358979323846F;
    Matrix4 projection = characterProjection(*view_.settings, aspect);
    view_.projectionMatrix = projection;
    skin_.viewFrustum = scene::extractFrustumPlanes(multiply(projection, view));
    if (view_.features.depthOnly) {
        view_.samplingProjectionMatrix = projection;
        view_.samplingJitter = {};
        surface_.referenceCamera = view_.settings->cameraView ? resolveReferenceCamera(*view_.settings->cameraView)
                                                               : std::nullopt;
        mesh::UniformBufferObject camera{};
        if (surface_.referenceCamera) {
            if (!surface_.referenceCameraPrepared)
                throw std::invalid_argument("Depth view requires a prepared reference camera");
            camera.referenceCamera = referenceRasterProjectionParameters(*surface_.referenceCamera);
        }
        const auto forward = normalize(subtract(view_.cameraTarget, view_.cameraPosition));
        camera.cameraPosition = {view_.cameraPosition[0], view_.cameraPosition[1], view_.cameraPosition[2], 1.F};
        camera.cameraForward = {forward[0], forward[1], forward[2], 0.F};
        std::memcpy(bindings_.uniformBuffers.at(frame.currentFrame).mapped, &camera, sizeof(camera));
        return;
    }
    if (lighting_.fog) {
        const auto camera = view_.cameraView();
        const auto& activation = view_.scene.viewFog.activationNode;
        const bool visible = activation.empty() ||
                             std::any_of(view_.scene.nodes.begin(), view_.scene.nodes.end(),
                                         [&](const auto& node) { return node.id == activation && node.visible; });
        lighting_.fog->update(frame.currentFrame, camera, {frame.swapchainWidth, frame.swapchainHeight}, aspect,
                         visible);
    }
    const auto* activeGrid = updateIrradianceVariant(frame.currentFrame);
    skinningFeature_.prepareTemporalFrame(frame);
    updateClusteredLighting(view, projection);
    const RenderSettings& settings = *view_.settings;
    Vector3 lightDirection =
        settings.showcasePreset == 1 ? normalize({0.62F, 0.68F, 0.38F}) : normalize({0.48F, 0.82F, 0.32F});
    const auto* mainSceneLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(view_.scene.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    const auto* mainCharacterLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(view_.scene.lights, scene::DirectionalLightReceiver::Characters)
            : nullptr;
    if (mainSceneLight) lightDirection = scaleVector(mainSceneLight->shape.direction, -1.F);
    if (frame.qaLightScan && !mainSceneLight) {
        const float angle = 2.0F * kPi * static_cast<float>(frame.capturedFrames % 120) / 119.0F;
        const auto initial = lightDirection;
        lightDirection = {std::cos(angle) * initial[0] - std::sin(angle) * initial[2], initial[1],
                          std::sin(angle) * initial[0] + std::cos(angle) * initial[2]};
    }
    // Positive split distances identify live cascades. Remaining slots are zero.
    shadows_.cascadeSplits = settings.shadow.cascadeFractions.resolve(
        settings.cameraNear, settings.shadowDistance, shadows_.activeShadowCascades);
    for (std::size_t c = shadows_.activeShadowCascades; c < mesh::kShadowCascadeCount; ++c)
        shadows_.cascadeLightViewProjections[c] = scale(1, 1, 1);
    const Vector3 cameraForward = normalize(subtract(view_.cameraTarget, view_.cameraPosition));
    const Vector3 worldUp = settings.cameraView ? settings.cameraView->up : Vector3{0.0F, 1.0F, 0.0F};
    const Vector3 cameraRight = normalize(cross(cameraForward, worldUp));
    const Vector3 cameraUp = normalize(cross(cameraRight, cameraForward));
    // Keep conservative shadow coverage around the shared geometry projection.
    const float halfFovTangent = 1.0F / std::abs(projection[5]);
    std::array<float, 4> cascadeDepthRanges{}, cascadeWorldDiameters{};
    float cascadeNear = settings.cameraNear;
    for (std::size_t cascade = 0; cascade < shadows_.activeShadowCascades; ++cascade) {
        const float cascadeFar = shadows_.cascadeSplits[cascade];
        std::array<Vector3, 8> corners{};
        std::size_t cornerIndex = 0;
        Vector3 center{};
        for (const float depth : {cascadeNear, cascadeFar}) {
            const float halfHeight =
                settings.cameraView && settings.cameraView->projection == CameraProjectionKind::Orthographic
                    ? settings.cameraView->orthoHeight * .5F
                    : depth * halfFovTangent;
            const float halfWidth = halfHeight * aspect;
            const Vector3 sliceCenter = addVectors(view_.cameraPosition, scaleVector(cameraForward, depth));
            const auto projectionShift = settings.cameraView
                                             ? cameraProjectionRayOffset(*settings.cameraView, cameraRight,
                                                                         cameraUp, halfWidth, halfHeight)
                                             : Vector3{};
            for (const float vertical : {-1.0F, 1.0F}) {
                for (const float horizontal : {-1.0F, 1.0F}) {
                    const Vector3 corner = addVectors(addVectors(sliceCenter, projectionShift),
                                                      addVectors(scaleVector(cameraRight, horizontal * halfWidth),
                                                                 scaleVector(cameraUp, vertical * halfHeight)));
                    corners[cornerIndex++] = corner;
                    center = addVectors(center, corner);
                }
            }
        }
        center = scaleVector(center, 1.0F / static_cast<float>(corners.size()));
        float radius = 0.0F;
        for (const Vector3& corner : corners) {
            radius = std::max(radius, vectorLength(subtract(corner, center)));
        }
        radius = std::max(std::ceil(radius * 16.0F) / 16.0F, 0.25F);
        const auto depthFit = settings.characterPresentation.showcaseBackdrop
                                  ? CascadeDepthFit{radius * 2.0F + 0.1F, 0.1F, radius * 4.1F}
                                  : computeCascadeDepthFit(radius, settings.shadowDistance);
        cascadeDepthRanges[cascade] = depthFit.farPlane - depthFit.nearPlane;
        cascadeWorldDiameters[cascade] = radius * 2.F;
        const Vector3 snapUp = std::abs(dot(lightDirection, worldUp)) > .97F ? Vector3{0, 0, 1} : worldUp;
        const Vector3 snapRight = normalize(cross(snapUp, lightDirection));
        const Vector3 snapVertical = normalize(cross(lightDirection, snapRight));
        const float worldTexel = 2 * radius / static_cast<float>(shadows_.cascadeResolution);
        const float dx = std::round(dot(center, snapRight) / worldTexel) * worldTexel - dot(center, snapRight);
        const float dy =
            std::round(dot(center, snapVertical) / worldTexel) * worldTexel - dot(center, snapVertical);
        center = addVectors(center, addVectors(scaleVector(snapRight, dx), scaleVector(snapVertical, dy)));
        const Vector3 lightEye = addVectors(center, scaleVector(lightDirection, depthFit.eyeDistance));
        const Vector3 lightUp =
            std::abs(dot(lightDirection, worldUp)) > 0.97F ? Vector3{0.0F, 0.0F, 1.0F} : worldUp;
        const Matrix4 lightView = lookAt(lightEye, center, lightUp);
        const Matrix4 lightProjection =
            orthographic(-radius, radius, -radius, radius, depthFit.nearPlane, depthFit.farPlane);
        shadows_.cascadeLightViewProjections[cascade] = multiply(lightProjection, lightView);
        shadows_.cascadeFrusta[cascade] = scene::extractFrustumPlanes(shadows_.cascadeLightViewProjections[cascade]);
        cascadeNear = cascadeFar;
    }

    mesh::UniformBufferObject uniform{};
    surface_.referenceCamera = settings.cameraView ? resolveReferenceCamera(*settings.cameraView) : std::nullopt;
    uniform.referenceCamera.control[2] = 0;
    if (surface_.referenceCamera) {
        if (!surface_.referenceCameraPrepared)
            throw std::invalid_argument(
                "Reference camera requires project reference programs prepared before scene loading");
        if (settings.antiAliasing == 3)
            throw std::invalid_argument("Reference camera requires a spatial anti-aliasing mode; temporal "
                                        "reference motion is not prepared");
        if (settings.screenSpaceReflection.enabled || lighting_.fog)
            throw std::invalid_argument("Reference camera screen-space reflection and view-fog projection "
                                        "require separate qualification");
        if (SceneReferenceDepthPass::active(surface_.referenceCamera).depth &&
            (!surface_.referencePass.ready() || view_.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT ||
             settings.antiAliasing == 4))
            throw std::invalid_argument(
                "Scene reference depth requires prepared single-sample spatial attachments");
        if (SceneReferenceDepthPass::active(surface_.referenceCamera).visibility &&
            !surface_.referencePass.targets().visibilityInputs())
            throw std::invalid_argument(
                "Scene reference visibility inputs must be prepared before scene loading");
        if (SceneReferenceDepthPass::active(surface_.referenceCamera).objects && !surface_.referencePass.hasObjects())
            throw std::invalid_argument(
                "Scene reference object visibility must be prepared before scene loading");
        uniform.referenceCamera = referenceRasterProjectionParameters(*surface_.referenceCamera);
        uniform.referenceCamera.control[3] = SceneReferenceDepthPass::active(surface_.referenceCamera).objects ? 1U : 0U;
    }
    // The actual view rotation is independent of sky projection scale.
    uniform.cameraRight = {view_.viewMatrix[0], view_.viewMatrix[4], view_.viewMatrix[8], view_.samplingJitter[0]};
    uniform.cameraUp = {view_.viewMatrix[1], view_.viewMatrix[5], view_.viewMatrix[9], view_.samplingJitter[1]};
    const auto& reflection = settings.screenSpaceReflection;
    const bool reflectionActive = screenSpaceReflectionActive(
        reflection, settings.sceneLightingEnabled, view_.qaIsolationMode, !(view_.qaEffectMode == 5 && !view_.qaEffectEnabled));
    const bool reflectionComputed =
        reflection_.screenReflectionPrepared() && reflection.algorithm == reflection_.algorithmRequest &&
        (!reflection_.projectedReflections || (view_.samplingProjectionMatrix[11] == -1 && view_.samplingProjectionMatrix[15] == 0 &&
                                    view_.samplingProjectionMatrix[10] < -1 && view_.samplingProjectionMatrix[14] < 0));
    uniform.screenReflectionWorldToClip = multiply(view_.samplingProjectionMatrix, view_.viewMatrix);
    uniform.screenReflectionTrace = {reflectionActive ? (reflectionComputed ? 2.F : 1.F) : 0.F,
                                     reflection.maxDistance, reflection.thickness, reflection.normalBias};
    uniform.screenReflectionQuality = {float(reflection.maxSteps), reflection.maxRoughness, reflection.edgeFade,
                                       reflection.strength};
    uniform.cascadeDepthRanges = cascadeDepthRanges;
    uniform.cascadeWorldDiameters = cascadeWorldDiameters;
    if (!std::isfinite(frame.timeSeconds) || std::abs(frame.timeSeconds) > std::numeric_limits<float>::max())
        throw std::invalid_argument("Invalid unlit presentation time");
    validateUnlitEffectFrame(settings.unlitEffects);
    uniform.unlitTimeExposure = {static_cast<float>(frame.timeSeconds), settings.unlitEffects.exposureGain,
                                 settings.unlitEffects.saturation, 0};
    uniform.unlitColorGain = {settings.unlitEffects.colorGain[0], settings.unlitEffects.colorGain[1],
                              settings.unlitEffects.colorGain[2], 0};
    const float skyScale =
        settings.cameraView && settings.cameraView->projection == CameraProjectionKind::Orthographic
            ? 0.F
            : halfFovTangent;
    uniform.skyRight = {cameraRight[0] * skyScale * aspect, cameraRight[1] * skyScale * aspect,
                        cameraRight[2] * skyScale * aspect, 0};
    uniform.skyUp = {cameraUp[0] * skyScale, cameraUp[1] * skyScale, cameraUp[2] * skyScale, 0};
    // skyParameters.w also selects the native mesh shadow filter. Use the
    // spare forward component for the studio backdrop, independently of it.
    uniform.skyForward = {cameraForward[0], cameraForward[1], cameraForward[2],
                          localLighting_ && settings.showcasePreset != 0 ? 1.F : 0.F};
    if (settings.cameraView) {
        const auto shift =
            cameraProjectionRayOffset(*settings.cameraView, cameraRight, cameraUp, skyScale * aspect, skyScale);
        for (unsigned axis = 0; axis < 3; ++axis) uniform.skyForward[axis] += shift[axis];
    }
    uniform.skyColor = {settings.sky.color[0], settings.sky.color[1], settings.sky.color[2], 1};
    if (settings.sky.mode == SkyMode::Procedural && skyScale > 0.F)
        writeSkyLayer(frame.sceneSnapshot ? *frame.sceneSnapshot : view_.scene, uniform.skyRight,
                      uniform.skyUp, uniform.skyColor, uniform.skyDetail,
                      frame.simulationPresentationSeconds.value_or(frame.timeSeconds), frame.skyDetailTier);
    uniform.skyParameters = {static_cast<float>(settings.sky.mode), settings.sky.intensity,
                             settings.sky.rotationDegrees * kPi / 180.F,
                             settings.characterPresentation.showcaseBackdrop ? 1.F : 0.F};
    uniform.clusterLighting = {settings.sceneLightingEnabled ? 1.F : 0.F, settings.sky.intensity,
                               settings.sky.rotationDegrees * kPi / 180.F,
                               float(settings.environmentSpecularModel)};
    uniform.cameraPosition = {
        view_.cameraPosition[0],
        view_.cameraPosition[1],
        view_.cameraPosition[2],
        1.0F,
    };
    uniform.cameraForward = {
        cameraForward[0],
        cameraForward[1],
        cameraForward[2],
        0.0F,
    };
    reflection_.shadingActive[view_.currentFrame] = reflectionActive;
    reflection_.active[view_.currentFrame] = reflectionActive && reflectionComputed;
    surface_.singlePassOpaqueActive = surface_.singlePassOpaquePrepared && bindings_.graphics.view().resolve != VK_NULL_HANDLE &&
                              settings.sceneLightingEnabled && !surface_.referenceCamera && !view_.gizmoActive &&
                              view_.selectedPrimitiveIndex < 0 && view_.qaIsolationMode == 0 && view_.qaEffectMode == 0 &&
                              (!reflectionActive || reflectionComputed);
    surface_.opaqueRadianceActive = !surface_.singlePassOpaqueActive && surface_.opaqueRadiance && reflection_.active[view_.currentFrame] &&
                            !surface_.referenceCamera && !view_.gizmoActive && view_.qaIsolationMode == 0 && view_.qaEffectMode == 0 &&
                            std::any_of(bindings_.sampling.opaqueRadiance().begin(), bindings_.sampling.opaqueRadiance().end(),
                                        [](VkPipeline p) { return p != VK_NULL_HANDLE; });
    reflection_.settings[view_.currentFrame] = reflection;
    auto& traceView = reflection_.views[view_.currentFrame];
    traceView.projection = view_.samplingProjectionMatrix;
    traceView.worldToClip = uniform.screenReflectionWorldToClip;
    for (unsigned axis = 0; axis < 3; ++axis) {
        traceView.position[axis] = uniform.cameraPosition[axis];
        traceView.right[axis] = uniform.cameraRight[axis];
        traceView.up[axis] = uniform.cameraUp[axis];
        traceView.forward[axis] = uniform.cameraForward[axis];
    }
    uniform.clusterGrid = {
        static_cast<float>(mesh::kClusterGridX),
        static_cast<float>(mesh::kClusterGridY),
        static_cast<float>(mesh::kClusterGridZ),
        static_cast<float>(lighting_.frameLights.lights().size()),
    };
    uniform.clusterDepth = {
        settings.cameraNear,
        settings.cameraFar,
        static_cast<float>(std::max(frame.swapchainWidth, 1U)),
        static_cast<float>(std::max(frame.swapchainHeight, 1U)),
    };
    uniform.cascadeSplits = {
        shadows_.cascadeSplits[0],
        shadows_.cascadeSplits[1],
        shadows_.cascadeSplits[2],
        shadows_.cascadeSplits[3],
    };
    uniform.renderingParameters = {
        settings.outline.silhouetteWidthPixels * (settings.antiAliasing == 2 ? 2.F : 1.F),
        settings.stylizedLightingEnabled ? settings.styleMaskStrength : 0.0F,
        settings.stylizedLightingEnabled ? settings.diffuseBandThreshold : -1.0F,
        mainShadowKernelParameter(shadows_.filter, settings.shadow.maximumFilterRadiusTexels),
    };
    constexpr std::array<std::array<float, 4>, 5> kShowcasePresets = {{
        {0.0F, 1.08F, 0.24F, 0.18F},
        {1.0F, 1.08F, 0.26F, 0.10F},
        {2.0F, 0.95F, 0.08F, 0.05F},
        {3.0F, 0.48F, 0.04F, 0.85F},
        {4.0F, 0.18F, 0.02F, 0.08F},
    }};
    uniform.showcaseParameters =
        kShowcasePresets[std::min<std::size_t>(settings.showcasePreset, kShowcasePresets.size() - 1)];
    uniform.qaParameters = {
        static_cast<float>(view_.qaIsolationMode),
        static_cast<float>(view_.qaEffectMode),
        view_.qaEffectEnabled ? 1.0F : 0.0F,
        view_.qaHarnessEnabled ? 1.0F : 0.0F,
    };
    view_.frameCharacterLight = mainCharacterLight && mainCharacterLight != mainSceneLight
                               ? scaleVector(mainCharacterLight->shape.direction, -1.F)
                               : lightDirection;
    uniform.faceLightDirection = {0, 0, -1, 0};
    uniform.faceSdfParameters = {
        inventory_.faceSdfPrepared && settings.faceSdf.enabled ? 1.0F : 0.0F,
        settings.faceSdf.threshold,
        settings.faceSdf.softness,
        settings.faceSdf.mirrorHorizontal ? 1.0F : 0.0F,
    };
    uniform.faceSdfShadowColor = settings.faceSdf.shadowColor;
    uniform.mainLightDirection = {lightDirection[0], lightDirection[1], lightDirection[2],
                                  (frame.qaLightScan || mainSceneLight) ? 1.0F : 0.0F};
    const auto& npr = settings.nprLighting;
    uniform.nprDirectionBias = {npr.ambientDirection[0], npr.ambientDirection[1], npr.ambientDirection[2],
                                npr.directionBias};
    uniform.nprGainFloor = {npr.directionGain, npr.directionFloor, npr.shadowOverride,
                            npr.useSceneIrradiance ? 1.F : 0.F};
    uniform.nprAmbientColor = {npr.ambientColor[0], npr.ambientColor[1], npr.ambientColor[2], npr.indoorMix};
    uniform.nprComposition = {npr.outdoorGain, npr.shadowAmbientGain, npr.litAmbientMix, npr.mainColorMix};
    uniform.nprMainRadiance = {1, 1, 1, 0};
    uniform.nprLightingParameters = {npr.enabled && settings.sceneLightingEnabled ? 1.F : 0.F, -1,
                                     npr.ambientWeight, npr.specularFloor};
    if (mainCharacterLight) {
        const auto id = mesh::MeshLighting::stableSceneLightId(mainCharacterLight->id);
        const auto& lights = lighting_.frameLights.lights();
        for (std::size_t index = 0; index < lights.size(); ++index)
            if (lights[index].stableId == id) {
                uniform.nprLightingParameters[1] = static_cast<float>(index);
                if (lights[index].shape.receivers.characters)
                    uniform.nprMainRadiance = {lights[index].color[0], lights[index].color[1],
                                               lights[index].color[2], lights[index].intensity};
                break;
            }
    }
    const auto& probe = view_.scene.reflectionProbe;
    const auto probeLod = probe.lodMapping ? probe.lodMapping->shaderParameters() : std::array<float, 3>{};
    uniform.probeCenter = {probe.center[0], probe.center[1], probe.center[2], probeLod[0]};
    uniform.probeHalfExtents = {probe.halfExtents[0], probe.halfExtents[1], probe.halfExtents[2], probeLod[1]};
    const auto projectionOrigin = probe.projectionOrigin.value_or(probe.capturePosition);
    uniform.probeCapture = {projectionOrigin[0], projectionOrigin[1], projectionOrigin[2], probeLod[2]};
    uniform.probeParameters = {!probe.texture.empty() ? 1.F : 0.F, probe.intensity, probe.blendDistance,
                               probe.boxProjection ? 1.F : 0.F};
    const auto& gi = view_.scene.irradianceVolume;
    const auto& origin = activeGrid ? activeGrid->origin : lighting_.irradianceVolume.origin;
    uniform.irradianceOriginSpacing = {origin[0], origin[1], origin[2],
                                       activeGrid ? activeGrid->spacing : lighting_.irradianceVolume.spacing};
    const auto& irradianceDimensions = activeGrid                 ? activeGrid->dimensions
                                       : lighting_.irradianceClipmapActive ? lighting_.irradianceClipmapDimensions
                                                                  : lighting_.irradianceVolume.dimensions;
    uniform.irradianceDimensionsEnabled = {
        float(irradianceDimensions[0]), float(irradianceDimensions[1]), float(irradianceDimensions[2]),
        float(irradianceGridQueryFlags(gi.sampling.enabledFlags(gi.enabled && (activeGrid || lighting_.irradianceClipmap ||
                                                                               !lighting_.irradianceVolume.cells.empty())),
                                       activeGrid ? activeGrid->basis : lighting_.irradianceVolume.basis))};
    uniform.irradianceParameters = {gi.intensity, gi.sampling.normalOffset, gi.sampling.jitterAmplitude,
                                    gi.sampling.phase};
    const auto& depthSource = surface_.overlaySceneDepth.at(view_.currentFrame);
    const bool depthAvailable = reflectionActive && reflectionComputed && depthSource.view != VK_NULL_HANDLE &&
                                depthSource.image.width == frame.swapchainWidth &&
                                depthSource.image.height == frame.swapchainHeight;
    const bool lit =
        view_.settings && view_.settings->sceneLightingEnabled && view_.settings->nprLighting.enabled;
    bindings_.sampling.beginFrame(view_.currentFrame, depthAvailable,
                         {uniform.clusterLighting[0], uniform.qaParameters[0], uniform.qaParameters[1],
                          uniform.qaParameters[2], uniform.screenReflectionTrace[0]},
                         lit, surface_.opaqueRadianceActive, view_.qaIsolationMode, view_.qaEffectMode);
    // Only the audited ordinary opaque path can use this copy. Its shaders
    // have no time-dependent texture layers or refraction.
    view_.staticCamera = uniform;
    view_.staticCamera.unlitTimeExposure[0] = 0.F;
    std::memcpy(bindings_.uniformBuffers[view_.currentFrame].mapped, &uniform, sizeof(uniform));
}

void CharacterSceneRenderer::updateClusteredLighting(const Matrix4& view, const Matrix4& projection) {
    std::vector<RenderLight> lights;
    lights.reserve(view_.scene.lights.size());
    const auto* mainSceneLight =
        view_.settings->sceneLightingEnabled
            ? scene::primaryDirectionalLight(view_.scene.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    for (const scene::SceneLightDesc& source : view_.scene.lights) {
        if (!source.enabled) {
            continue;
        }
        const Vector3 viewPosition = transformPosition(view, source.position);
        const float depth = -viewPosition[2];
        if (source.shape.type != LightKind::Directional &&
            !source.shape.characterResponse.isProjectedColorBlend() &&
            (depth + source.radius < view_.settings->cameraNear || source.radius <= 0.0F)) {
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
    lighting_.frameLights.setLights(std::move(lights), mesh::kMaxSceneLights);
    const bool orthographic = view_.settings->cameraView &&
                              view_.settings->cameraView->projection == CameraProjectionKind::Orthographic;
    const ClusterGridDesc gridDesc{
        mesh::kClusterGridX,
        mesh::kClusterGridY,
        mesh::kClusterGridZ,
        view_.settings->cameraNear,
        view_.settings->cameraFar,
        projection[0],
        projection[5],
        orthographic,
        orthographic ? projection[12] : -projection[8],
        orthographic ? projection[13] : -projection[9],
    };
    if (!lighting_.clusteredLightGrid)
        lighting_.clusteredLightGrid = std::make_unique<ClusteredLightGrid>(gridDesc);
    else if (lighting_.clusteredLightGrid->desc() != gridDesc)
        lighting_.clusteredLightGrid->configure(gridDesc);
    auto& grid = *lighting_.clusteredLightGrid;
    grid.assign(lighting_.frameLights.lights());
    lighting_.frameLights.gpuData(lighting_.packedLights);
    const auto& receivers = grid.gpuReceiverData();
    if (!lighting_.clusteredLightingReported) {
        azurerender::RuntimeDiagnostics::instance().print(
            "render", "Clustered lighting: " + std::to_string(lighting_.frameLights.lights().size()) + " lights, " +
                          std::to_string(grid.referenceCount()) + " cluster references, " +
                          std::to_string(receivers.indices.size()) + " stored receiver indices");
        lighting_.clusteredLightingReported = true;
    }

    rhi::GpuBuffer& lightBuffer = lighting_.lightBuffers[view_.currentFrame];
    std::memset(lightBuffer.mapped, 0, static_cast<std::size_t>(lightBuffer.size));
    if (!lighting_.packedLights.empty()) {
        std::memcpy(lightBuffer.mapped, lighting_.packedLights.data(), lighting_.packedLights.size() * sizeof(RenderLightGpu));
    }
    rhi::GpuBuffer& headerBuffer = lighting_.clusterHeaderBuffers[view_.currentFrame];
    rhi::GpuBuffer& indexBuffer = lighting_.clusterIndexBuffers[view_.currentFrame];
    using Header = ClusteredLightGrid::ReceiverData::Header;
    if (receivers.headers.size() > headerBuffer.size / sizeof(Header) ||
        receivers.indices.size() > indexBuffer.size / sizeof(std::uint32_t))
        throw std::runtime_error("Cluster receiver data exceeds buffer capacity");
    std::memcpy(headerBuffer.mapped, receivers.headers.data(), receivers.headers.size() * sizeof(Header));
    if (!receivers.indices.empty())
        std::memcpy(indexBuffer.mapped, receivers.indices.data(), receivers.indices.size() * sizeof(std::uint32_t));
}

} // namespace azurerender
