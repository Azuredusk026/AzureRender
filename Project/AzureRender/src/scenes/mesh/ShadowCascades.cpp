#include "scenes/mesh/ShadowFeature.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "render/CameraProjection.hpp"
#include "render/CascadedShadow.hpp"
#include "render/RenderMath.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender {
using namespace internal;

ShadowFeature::CascadeScale ShadowFeature::fitCascades(const mesh::CameraBasis& camera, const Vector3& lightDirection) {
    const auto& [cameraForward, cameraRight, cameraUp, worldUp, aspect, halfFovTangent] = camera;
    const auto& settings = *view_.settings;
    CascadeScale scaleInfo;
    // Positive split distances identify live cascades. Remaining slots are zero.
    shadows_.cascadeSplits = settings.shadow.cascadeFractions.resolve(settings.cameraNear, settings.shadowDistance,
                                                                      shadows_.activeShadowCascades);
    for (std::size_t c = shadows_.activeShadowCascades; c < mesh::kShadowCascadeCount; ++c)
        shadows_.cascadeLightViewProjections[c] = scale(1, 1, 1);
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
            const auto projectionShift =
                settings.cameraView
                    ? cameraProjectionRayOffset(*settings.cameraView, cameraRight, cameraUp, halfWidth, halfHeight)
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
        scaleInfo.depthRanges[cascade] = depthFit.farPlane - depthFit.nearPlane;
        scaleInfo.worldDiameters[cascade] = radius * 2.F;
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
        shadows_.cascadeFrusta[cascade] =
            scene::extractFrustumPlanes(shadows_.cascadeLightViewProjections[cascade]);
        cascadeNear = cascadeFar;
    }

    return scaleInfo;
}
} // namespace azurerender
