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
#include "scene/DirectionalLightSelection.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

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
using namespace internal;

std::uint64_t CharacterSceneRenderer::stableSceneLightId(std::string_view id) {
    std::uint64_t result = 1469598103934665603ULL;
    for (const unsigned char value : id) {
        result ^= value;
        result *= 1099511628211ULL;
    }
    return result;
}

const CharacterSceneRenderer::GridVariant* CharacterSceneRenderer::updateIrradianceVariant(std::size_t frame) {
    if (irradianceVariants_.empty()) return nullptr;
    const auto index = scene_.irradianceVolume.select([&](const std::string& id) {
        return std::any_of(scene_.nodes.begin(), scene_.nodes.end(),
                           [&](const auto& node) { return node.id == id && node.visible; });
    });
    if (activeIrradianceVariant_ != index) {
        if (activeIrradianceVariant_) ++temporalSceneGeneration_;
        activeIrradianceVariant_ = index;
        const auto& variants = scene_.irradianceVolume.variants;
        RuntimeDiagnostics::instance().info(
            "render", "Irradiance selection: " + (index == variants.size() ? std::string("environment")
                                                                           : variants[index].activationNode));
    }
    if (index == irradianceVariants_.size()) return nullptr;
    const auto& grid = irradianceVariants_.at(index);
    // Frame acquisition retires this slot before its mapped storage can change.
    auto& resident = irradianceFrameSelections_.at(frame);
    if (resident != index) {
        auto& buffer = irradianceFrameBuffers_.at(frame);
        const auto bytes = grid.rows.size() * sizeof(grid.rows[0]);
        std::memcpy(buffer.mapped, grid.rows.data(), bytes);
        allocator_->flush(buffer, 0, bytes);
        resident = index;
    }
    return &grid;
}

void CharacterSceneRenderer::updateUniformBuffer(const SceneFrameData& frame) {
    animationFrames_ = frame.animations;
    playback_.advance(frame.deltaSeconds);

    const Vector3 center = {
        footPivot_[0],
        (sceneMeshes_.front().boundsMin[1] + sceneMeshes_.front().boundsMax[1]) * 0.5F,
        footPivot_[2],
    };
    const float largestExtent = std::max({
        sceneMeshes_.front().boundsMax[0] - sceneMeshes_.front().boundsMin[0],
        sceneMeshes_.front().boundsMax[1] - sceneMeshes_.front().boundsMin[1],
        sceneMeshes_.front().boundsMax[2] - sceneMeshes_.front().boundsMin[2],
    });
    const float fitScale = largestExtent > 0.0F ? 2.5F / largestExtent : 1.0F;
    const Matrix4 model =
        multiply(rotationY(rotationAngle_),
                 multiply(uniformScale(fitScale), translation(-center[0], -center[1], -center[2])));
    currentModel_ = sceneWorldCoordinates_ ? scene::identityMatrix() : model;
    const Matrix4 view = characterView(*renderSettings_, cameraPosition_, cameraTarget_);
    viewMatrix_ = view;
    const float aspect = frame.projectionAspect();
    constexpr float kPi = 3.14159265358979323846F;
    Matrix4 projection = characterProjection(*renderSettings_, aspect);
    projectionMatrix_ = projection;
    if (viewFog_) {
        auto camera = renderSettings_->cameraView.value_or(CameraViewDescriptor{});
        if (!renderSettings_->cameraView) {
            camera.position = cameraPosition_;
            camera.target = cameraTarget_;
            camera.fov = 2.F * std::atan(1.F / std::abs(projection[5]));
            camera.nearPlane = renderSettings_->cameraNear;
            camera.farPlane = renderSettings_->cameraFar;
        }
        const auto& activation = scene_.viewFog.activationNode;
        const bool visible = activation.empty() ||
                             std::any_of(scene_.nodes.begin(), scene_.nodes.end(),
                                         [&](const auto& node) { return node.id == activation && node.visible; });
        viewFog_->update(frame.currentFrame, camera, {frame.swapchainWidth, frame.swapchainHeight}, aspect,
                         visible);
    }
    const auto* activeGrid = updateIrradianceVariant(frame.currentFrame);
    prepareTemporalFrame(frame);
    updateClusteredLighting(view, projection, std::max(frame.swapchainWidth, 1U),
                            std::max(frame.swapchainHeight, 1U));
    viewFrustum_ = scene::extractFrustumPlanes(multiply(projection, view));
    const RenderSettings& settings = *renderSettings_;
    Vector3 lightDirection =
        settings.showcasePreset == 1 ? normalize({0.62F, 0.68F, 0.38F}) : normalize({0.48F, 0.82F, 0.32F});
    const auto* mainSceneLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(scene_.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    const auto* mainCharacterLight =
        settings.sceneLightingEnabled
            ? scene::primaryDirectionalLight(scene_.lights, scene::DirectionalLightReceiver::Characters)
            : nullptr;
    if (mainSceneLight) lightDirection = scaleVector(mainSceneLight->shape.direction, -1.F);
    if (frame.qaLightScan && !mainSceneLight) {
        const float angle = 2.0F * kPi * static_cast<float>(frame.capturedFrames % 120) / 119.0F;
        const auto initial = lightDirection;
        lightDirection = {std::cos(angle) * initial[0] - std::sin(angle) * initial[2], initial[1],
                          std::sin(angle) * initial[0] + std::cos(angle) * initial[2]};
    }
    // Positive split distances identify live cascades. Remaining slots are zero.
    cascadeSplits_ = {};
    if (activeShadowCascades_ != 0) {
        const auto splits =
            computeCascadeSplits(settings.cameraNear, settings.shadowDistance, activeShadowCascades_, 0.65F);
        std::copy(splits.begin(), splits.end(), cascadeSplits_.begin());
    }
    for (std::size_t c = activeShadowCascades_; c < kShadowCascadeCount; ++c)
        cascadeLightViewProjections_[c] = scale(1, 1, 1);
    const Vector3 cameraForward = normalize(subtract(cameraTarget_, cameraPosition_));
    const Vector3 worldUp = settings.cameraView ? settings.cameraView->up : Vector3{0.0F, 1.0F, 0.0F};
    const Vector3 cameraRight = normalize(cross(cameraForward, worldUp));
    const Vector3 cameraUp = normalize(cross(cameraRight, cameraForward));
    // Keep conservative shadow coverage around the shared geometry projection.
    const float halfFovTangent = 1.0F / std::abs(projection[5]);
    std::array<float, 4> cascadeDepthRanges{}, cascadeWorldDiameters{};
    float cascadeNear = settings.cameraNear;
    for (std::size_t cascade = 0; cascade < activeShadowCascades_; ++cascade) {
        const float cascadeFar = cascadeSplits_[cascade];
        std::array<Vector3, 8> corners{};
        std::size_t cornerIndex = 0;
        Vector3 center{};
        for (const float depth : {cascadeNear, cascadeFar}) {
            const float halfHeight =
                settings.cameraView && settings.cameraView->projection == CameraProjectionKind::Orthographic
                    ? settings.cameraView->orthoHeight * .5F
                    : depth * halfFovTangent;
            const float halfWidth = halfHeight * aspect;
            const Vector3 sliceCenter = addVectors(cameraPosition_, scaleVector(cameraForward, depth));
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
        const float worldTexel = 2 * radius / static_cast<float>(shadowCascadeResolution_);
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
        cascadeLightViewProjections_[cascade] = multiply(lightProjection, lightView);
        shadowCascadeFrusta_[cascade] = scene::extractFrustumPlanes(cascadeLightViewProjections_[cascade]);
        cascadeNear = cascadeFar;
    }

    UniformBufferObject uniform{};
    referenceCamera_ = settings.cameraView ? resolveReferenceCamera(*settings.cameraView) : std::nullopt;
    uniform.referenceCamera.control[2] = 0;
    if (referenceCamera_) {
        if (!referenceCameraPrepared_)
            throw std::invalid_argument(
                "Reference camera requires project reference programs prepared before scene loading");
        if (settings.antiAliasing == 3)
            throw std::invalid_argument("Reference camera requires a spatial anti-aliasing mode; temporal "
                                        "reference motion is not prepared");
        if (settings.screenSpaceReflection.enabled || viewFog_)
            throw std::invalid_argument("Reference camera screen-space reflection and view-fog projection "
                                        "require separate qualification");
        if (SceneReferenceDepthPass::active(referenceCamera_).depth &&
            (!referencePass_.ready() || rasterizationSamples_ != VK_SAMPLE_COUNT_1_BIT ||
             settings.antiAliasing == 4))
            throw std::invalid_argument(
                "Scene reference depth requires prepared single-sample spatial attachments");
        if (SceneReferenceDepthPass::active(referenceCamera_).visibility &&
            !referencePass_.targets().visibilityInputs())
            throw std::invalid_argument(
                "Scene reference visibility inputs must be prepared before scene loading");
        if (SceneReferenceDepthPass::active(referenceCamera_).objects && !referencePass_.hasObjects())
            throw std::invalid_argument(
                "Scene reference object visibility must be prepared before scene loading");
        uniform.referenceCamera = referenceRasterProjectionParameters(*referenceCamera_);
        uniform.referenceCamera.control[3] = SceneReferenceDepthPass::active(referenceCamera_).objects ? 1U : 0U;
    }
    // The actual view rotation is independent of sky projection scale.
    uniform.cameraRight = {viewMatrix_[0], viewMatrix_[4], viewMatrix_[8], samplingJitter_[0]};
    uniform.cameraUp = {viewMatrix_[1], viewMatrix_[5], viewMatrix_[9], samplingJitter_[1]};
    const auto& reflection = settings.screenSpaceReflection;
    const bool reflectionActive = screenSpaceReflectionActive(
        reflection, settings.sceneLightingEnabled, qaIsolationMode_, !(qaEffectMode_ == 5 && !qaEffectEnabled_));
    const bool reflectionComputed =
        screenReflectionPrepared() && reflection.algorithm == reflectionAlgorithmRequest_ &&
        (!projectedReflections_ || (samplingProjectionMatrix_[11] == -1 && samplingProjectionMatrix_[15] == 0 &&
                                    samplingProjectionMatrix_[10] < -1 && samplingProjectionMatrix_[14] < 0));
    uniform.screenReflectionWorldToClip = multiply(samplingProjectionMatrix_, viewMatrix_);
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
    uniform.skyForward = {cameraForward[0], cameraForward[1], cameraForward[2], 0};
    if (settings.cameraView) {
        const auto shift =
            cameraProjectionRayOffset(*settings.cameraView, cameraRight, cameraUp, skyScale * aspect, skyScale);
        for (unsigned axis = 0; axis < 3; ++axis) uniform.skyForward[axis] += shift[axis];
    }
    uniform.skyColor = {settings.sky.color[0], settings.sky.color[1], settings.sky.color[2], 1};
    uniform.skyParameters = {static_cast<float>(settings.sky.mode), settings.sky.intensity,
                             settings.sky.rotationDegrees * kPi / 180.F,
                             localLighting_ && settings.showcasePreset != 0
                                 ? 2.F
                                 : (settings.characterPresentation.showcaseBackdrop ? 1.F : 0.F)};
    uniform.clusterLighting = {settings.sceneLightingEnabled ? 1.F : 0.F, settings.sky.intensity,
                               settings.sky.rotationDegrees * kPi / 180.F,
                               float(settings.environmentSpecularModel)};
    uniform.cameraPosition = {
        cameraPosition_[0],
        cameraPosition_[1],
        cameraPosition_[2],
        1.0F,
    };
    uniform.cameraForward = {
        cameraForward[0],
        cameraForward[1],
        cameraForward[2],
        0.0F,
    };
    reflectionShadingActive_[currentFrame_] = reflectionActive;
    reflectionActive_[currentFrame_] = reflectionActive && reflectionComputed;
    singlePassOpaqueActive_ = singlePassOpaquePrepared_ && graphics_.view().resolve != VK_NULL_HANDLE &&
                              settings.sceneLightingEnabled && !referenceCamera_ && !gizmoActive_ &&
                              selectedPrimitiveIndex_ < 0 && qaIsolationMode_ == 0 && qaEffectMode_ == 0 &&
                              (!reflectionActive || reflectionComputed);
    opaqueRadianceActive_ = !singlePassOpaqueActive_ && opaqueRadiance_ && reflectionActive_[currentFrame_] &&
                            !referenceCamera_ && !gizmoActive_ && qaIsolationMode_ == 0 && qaEffectMode_ == 0 &&
                            std::any_of(sampling_.opaqueRadiance().begin(), sampling_.opaqueRadiance().end(),
                                        [](VkPipeline p) { return p != VK_NULL_HANDLE; });
    reflectionSettings_[currentFrame_] = reflection;
    auto& traceView = reflectionViews_[currentFrame_];
    traceView.projection = samplingProjectionMatrix_;
    traceView.worldToClip = uniform.screenReflectionWorldToClip;
    for (unsigned axis = 0; axis < 3; ++axis) {
        traceView.position[axis] = uniform.cameraPosition[axis];
        traceView.right[axis] = uniform.cameraRight[axis];
        traceView.up[axis] = uniform.cameraUp[axis];
        traceView.forward[axis] = uniform.cameraForward[axis];
    }
    uniform.clusterGrid = {
        static_cast<float>(kClusterGridX),
        static_cast<float>(kClusterGridY),
        static_cast<float>(kClusterGridZ),
        static_cast<float>(frameLights_.lights().size()),
    };
    uniform.clusterDepth = {
        settings.cameraNear,
        settings.cameraFar,
        static_cast<float>(std::max(frame.swapchainWidth, 1U)),
        static_cast<float>(std::max(frame.swapchainHeight, 1U)),
    };
    uniform.cascadeSplits = {
        cascadeSplits_[0],
        cascadeSplits_[1],
        cascadeSplits_[2],
        cascadeSplits_[3],
    };
    uniform.renderingParameters = {
        settings.outline.silhouetteWidthPixels * (settings.antiAliasing == 2 ? 2.F : 1.F),
        settings.stylizedLightingEnabled ? settings.styleMaskStrength : 0.0F,
        settings.stylizedLightingEnabled ? settings.diffuseBandThreshold : -1.0F,
        settings.shadow.maximumFilterRadiusTexels,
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
        static_cast<float>(qaIsolationMode_),
        static_cast<float>(qaEffectMode_),
        qaEffectEnabled_ ? 1.0F : 0.0F,
        qaHarnessEnabled_ ? 1.0F : 0.0F,
    };
    frameCharacterLight_ = mainCharacterLight && mainCharacterLight != mainSceneLight
                               ? scaleVector(mainCharacterLight->shape.direction, -1.F)
                               : lightDirection;
    uniform.faceLightDirection = {0, 0, -1, 0};
    uniform.faceSdfParameters = {
        faceSdfPrepared_ && settings.faceSdf.enabled ? 1.0F : 0.0F,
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
        const auto id = stableSceneLightId(mainCharacterLight->id);
        const auto& lights = frameLights_.lights();
        for (std::size_t index = 0; index < lights.size(); ++index)
            if (lights[index].stableId == id) {
                uniform.nprLightingParameters[1] = static_cast<float>(index);
                if (lights[index].shape.receivers.characters)
                    uniform.nprMainRadiance = {lights[index].color[0], lights[index].color[1],
                                               lights[index].color[2], lights[index].intensity};
                break;
            }
    }
    const auto& probe = scene_.reflectionProbe;
    const auto probeLod = probe.lodMapping ? probe.lodMapping->shaderParameters() : std::array<float, 3>{};
    uniform.probeCenter = {probe.center[0], probe.center[1], probe.center[2], probeLod[0]};
    uniform.probeHalfExtents = {probe.halfExtents[0], probe.halfExtents[1], probe.halfExtents[2], probeLod[1]};
    const auto projectionOrigin = probe.projectionOrigin.value_or(probe.capturePosition);
    uniform.probeCapture = {projectionOrigin[0], projectionOrigin[1], projectionOrigin[2], probeLod[2]};
    uniform.probeParameters = {!probe.texture.empty() ? 1.F : 0.F, probe.intensity, probe.blendDistance,
                               probe.boxProjection ? 1.F : 0.F};
    const auto& gi = scene_.irradianceVolume;
    const auto& origin = activeGrid ? activeGrid->origin : irradianceVolume_.origin;
    uniform.irradianceOriginSpacing = {origin[0], origin[1], origin[2],
                                       activeGrid ? activeGrid->spacing : irradianceVolume_.spacing};
    const auto& irradianceDimensions = activeGrid                 ? activeGrid->dimensions
                                       : irradianceClipmapActive_ ? irradianceClipmapDimensions_
                                                                  : irradianceVolume_.dimensions;
    uniform.irradianceDimensionsEnabled = {
        float(irradianceDimensions[0]), float(irradianceDimensions[1]), float(irradianceDimensions[2]),
        float(irradianceGridQueryFlags(gi.sampling.enabledFlags(gi.enabled && (activeGrid || irradianceClipmap_ ||
                                                                               !irradianceVolume_.cells.empty())),
                                       activeGrid ? activeGrid->basis : irradianceVolume_.basis))};
    uniform.irradianceParameters = {gi.intensity, gi.sampling.normalOffset, gi.sampling.jitterAmplitude,
                                    gi.sampling.phase};
    const auto& depthSource = overlaySceneDepth_.at(currentFrame_);
    const bool depthAvailable = reflectionActive && reflectionComputed && depthSource.view != VK_NULL_HANDLE &&
                                depthSource.image.width == frame.swapchainWidth &&
                                depthSource.image.height == frame.swapchainHeight;
    const bool lit =
        renderSettings_ && renderSettings_->sceneLightingEnabled && renderSettings_->nprLighting.enabled;
    sampling_.beginFrame(currentFrame_, depthAvailable,
                         {uniform.clusterLighting[0], uniform.qaParameters[0], uniform.qaParameters[1],
                          uniform.qaParameters[2], uniform.screenReflectionTrace[0]},
                         lit, opaqueRadianceActive_, qaIsolationMode_, qaEffectMode_);
    // Only the audited ordinary opaque path can use this copy. Its shaders
    // have no time-dependent texture layers or refraction.
    staticCamera_ = uniform;
    staticCamera_.unlitTimeExposure[0] = 0.F;
    std::memcpy(uniformBuffers_[currentFrame_].mapped, &uniform, sizeof(uniform));
}

void CharacterSceneRenderer::updateClusteredLighting(const Matrix4& view, const Matrix4& projection,
                                                     const std::uint32_t width, const std::uint32_t height) {
    (void)width;
    (void)height;
    std::vector<RenderLight> lights;
    lights.reserve(scene_.lights.size());
    const auto* mainSceneLight =
        renderSettings_->sceneLightingEnabled
            ? scene::primaryDirectionalLight(scene_.lights, scene::DirectionalLightReceiver::Surfaces)
            : nullptr;
    for (const scene::SceneLightDesc& source : scene_.lights) {
        if (!source.enabled) {
            continue;
        }
        const Vector3 viewPosition = transformPosition(view, source.position);
        const float depth = -viewPosition[2];
        if (source.shape.type != LightKind::Directional &&
            !source.shape.characterResponse.isProjectedColorBlend() &&
            (depth + source.radius < renderSettings_->cameraNear || source.radius <= 0.0F)) {
            continue;
        }
        const float clipX = projection[0] * viewPosition[0] + projection[4] * viewPosition[1] +
                            projection[8] * viewPosition[2] + projection[12];
        const float clipY = projection[1] * viewPosition[0] + projection[5] * viewPosition[1] +
                            projection[9] * viewPosition[2] + projection[13];
        const float clipW = projection[3] * viewPosition[0] + projection[7] * viewPosition[1] +
                            projection[11] * viewPosition[2] + projection[15];
        RenderLight light{};
        light.stableId = stableSceneLightId(source.id);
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
    frameLights_.setLights(std::move(lights), kMaxSceneLights);
    const ClusterGridDesc gridDesc{
        kClusterGridX,
        kClusterGridY,
        kClusterGridZ,
        renderSettings_->cameraNear,
        renderSettings_->cameraFar,
        projection[0],
        projection[5],
        renderSettings_->cameraView &&
            renderSettings_->cameraView->projection == CameraProjectionKind::Orthographic,
        renderSettings_->cameraView &&
                renderSettings_->cameraView->projection == CameraProjectionKind::Orthographic
            ? projection[12]
            : -projection[8],
        renderSettings_->cameraView &&
                renderSettings_->cameraView->projection == CameraProjectionKind::Orthographic
            ? projection[13]
            : -projection[9],
    };
    if (!clusteredLightGrid_)
        clusteredLightGrid_ = std::make_unique<ClusteredLightGrid>(gridDesc);
    else if (clusteredLightGrid_->desc() != gridDesc)
        clusteredLightGrid_->configure(gridDesc);
    auto& grid = *clusteredLightGrid_;
    grid.assign(frameLights_.lights());
    packedLights_ = frameLights_.gpuData();
    grid.gpuReceiverData(packedClusterHeaders_, packedClusterIndices_);
    if (!clusteredLightingReported_) {
        azurerender::RuntimeDiagnostics::instance().print(
            "render", "Clustered lighting: " + std::to_string(frameLights_.lights().size()) + " lights, " +
                          std::to_string(grid.gpuIndexData().size()) + " cluster references, " +
                          std::to_string(packedClusterIndices_.size()) + " receiver references");
        clusteredLightingReported_ = true;
    }

    rhi::GpuBuffer& lightBuffer = lightBuffers_[currentFrame_];
    std::memset(lightBuffer.mapped, 0, static_cast<std::size_t>(lightBuffer.size));
    if (!packedLights_.empty()) {
        std::memcpy(lightBuffer.mapped, packedLights_.data(), packedLights_.size() * sizeof(RenderLightGpu));
    }
    rhi::GpuBuffer& headerBuffer = clusterHeaderBuffers_[currentFrame_];
    std::memcpy(headerBuffer.mapped, packedClusterHeaders_.data(),
                packedClusterHeaders_.size() * sizeof(std::array<std::uint32_t, 2>));
    rhi::GpuBuffer& indexBuffer = clusterIndexBuffers_[currentFrame_];
    if (!packedClusterIndices_.empty()) {
        if (packedClusterIndices_.size() > indexBuffer.size / sizeof(std::uint32_t)) {
            throw std::runtime_error("Cluster light index buffer capacity exceeded");
        }
        std::memcpy(indexBuffer.mapped, packedClusterIndices_.data(),
                    packedClusterIndices_.size() * sizeof(std::uint32_t));
    }
}

} // namespace azurerender
