#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "render/RenderMath.hpp"
#include "render/CameraProjection.hpp"
#include "render/sky/SkyLayerUniform.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender {
using namespace internal;

void mesh::MeshFrameBuilder::buildView(const SceneFrameData& frame, const Vector3& cameraForward) {
    const auto& settings = *data_.view.settings;
    auto& uniform = data_.view.staticCamera;
    uniform = {};
    // The actual view rotation is independent of sky projection scale.
    uniform.view.cameraRight = {data_.view.viewMatrix[0], data_.view.viewMatrix[4], data_.view.viewMatrix[8],
                                data_.view.samplingJitter[0]};
    uniform.view.cameraUp = {data_.view.viewMatrix[1], data_.view.viewMatrix[5], data_.view.viewMatrix[9],
                             data_.view.samplingJitter[1]};
    uniform.view.worldToClip = multiply(data_.view.samplingProjectionMatrix, data_.view.viewMatrix);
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
    uniform.view.clipViewport = {
        settings.cameraNear,
        settings.cameraFar,
        static_cast<float>(std::max(frame.swapchainWidth, 1U)),
        static_cast<float>(std::max(frame.swapchainHeight, 1U)),
    };
    data_.surface.referenceCamera =
        settings.cameraView ? resolveReferenceCamera(*settings.cameraView) : std::nullopt;
    uniform.referenceCamera.control[2] = 0;
    if (data_.surface.referenceCamera) {
        if (!data_.surface.referenceCameraPrepared)
            throw std::invalid_argument(
                "Reference camera requires project reference programs prepared before scene loading");
        if (data_.view.features.depthOnly) {
            uniform.referenceCamera = referenceRasterProjectionParameters(*data_.surface.referenceCamera);
            return;
        }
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
}

void mesh::MeshFrameBuilder::buildSky(const SceneFrameData& frame, const CameraBasis& basis) {
    constexpr float kPi = 3.14159265358979323846F;
    const auto& settings = *data_.view.settings;
    auto& uniform = data_.view.staticCamera;
    const float skyScale =
        settings.cameraView && settings.cameraView->projection == CameraProjectionKind::Orthographic
            ? 0.F
            : basis.halfFovTangent;
    uniform.sky.skyRight = {basis.right[0] * skyScale * basis.aspect, basis.right[1] * skyScale * basis.aspect,
                            basis.right[2] * skyScale * basis.aspect, 0};
    uniform.sky.skyUp = {basis.up[0] * skyScale, basis.up[1] * skyScale, basis.up[2] * skyScale, 0};
    uniform.sky.skyForward = {basis.forward[0], basis.forward[1], basis.forward[2],
                              localLighting_ && settings.showcasePreset != 0 && !settings.sky.world.selected() ? 1.F : 0.F};
    if (settings.cameraView) {
        const auto shift = cameraProjectionRayOffset(*settings.cameraView, basis.right, basis.up,
                                                     skyScale * basis.aspect, skyScale);
        for (unsigned axis = 0; axis < 3; ++axis)
            uniform.sky.skyForward[axis] += shift[axis];
    }
    uniform.sky.skyColor = {settings.sky.color[0], settings.sky.color[1], settings.sky.color[2], 1};
    if (settings.sky.mode == SkyMode::Procedural && skyScale > 0.F)
        writeSkyLayer(frame.sceneSnapshot ? *frame.sceneSnapshot : data_.view.scene, uniform.sky.skyRight,
                      uniform.sky.skyUp, uniform.sky.skyColor, uniform.skyDetail,
                      frame.simulationPresentationSeconds.value_or(frame.timeSeconds), frame.skyDetailTier);
    if (settings.sky.mode == SkyMode::Environment) {
        uniform.sky.skyRight[3] = settings.sky.world.backgroundBlur;
        uniform.sky.skyColor[3] = settings.sky.world.backgroundOpacity;
    }
    uniform.sky.skyParameters = {static_cast<float>(settings.sky.mode), settings.sky.backgroundGain(),
                                 settings.sky.rotationDegrees * kPi / 180.F,
                                 settings.sky.world.selected() ? -1.F :
                                     (settings.characterPresentation.showcaseBackdrop ? 1.F : 0.F)};
    if (data_.bindings.sky) {
        const auto& sky = uniform.sky;
        data_.bindings.sky->update(frame.currentFrame, settings.sky.activeMaterial(),
                                   {sky.skyRight, sky.skyUp, sky.skyForward, sky.skyColor, sky.skyParameters,
                                    uniform.skyDetail}, data_.view.cameraView().farPlane, data_.view.cameraView().position);
    }
}
} // namespace azurerender
