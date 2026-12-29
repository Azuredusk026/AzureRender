#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshLighting.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "scenes/mesh/ReflectionResources.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/sky/SkyMaterial.hpp"
#include "scenes/StaticSnapshotReuse.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender {
bool OpaqueAndTransparentFeature::prepareStaticDraws(const RenderContext& context, std::uint64_t previous) {
    const auto& s = *skin_.snapshot;
    const auto& settings = s.settings;
    const auto fallback = [this] {
        surface_.staticDraws.invalidate();
        return false;
    };
    if (!s.singlePassOpaqueActive || s.frameIndex != context.currentFrame || view_.currentFrame != s.frameIndex ||
        context.currentFrame >= mesh::kMaxFramesInFlight || !context.depthTestEnabled ||
        !context.renderExtent.width || !context.renderExtent.height || s.instances.empty() ||
        view_.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT ||
        context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT || settings.antiAliasing > 1 ||
        settings.diagnosticView || settings.screenSpaceReflection.enabled ||
        settings.characterPresentation.platformEnabled || surface_.referenceCamera ||
        surface_.referencePass.ready() || surface_.referencePass.hasObjects() || surface_.surfaceRadiance ||
        surface_.opaqueRadianceActive || shadows_.history || !s.objectShadowPages.empty() || lighting_.fog ||
        reflection_.planar || lighting_.indirectLight || view_.scene.irradianceVolume.enabled ||
        view_.scene.reflectionProbe.field || !s.nodeWorldOpacities.empty() || s.indirectBuffer ||
        view_.gizmoActive || view_.selectedPrimitiveIndex >= 0 || view_.qaIsolationMode || view_.qaEffectMode ||
        surface_.snapshotMultisampling || s.instances.size() != skin_.instancePoses.size())
        return fallback();

    // Mesh data and material descriptors are immutable for a renderer load.
    // Pipeline rebuilds, resource replacement and scene reuse invalidate all slots.
    auto key = surface_.staticDraws.begin();
    auto& shadow = key.shadow;
    auto& opaque = key.opaque;
    shadow.add(view_.temporalSceneGeneration, context.shadowImage, context.shadowImageView,
               context.shadowFramebuffer, context.shadowRenderPass, context.shadowMapSize, context.shadowFormat,
               context.shadowCascadeCount, context.faceCullingEnabled, shadows_.cascadeLightViewProjections);
    shadow.add(inventory_.meshResourceCount());
    for (std::uint32_t index = 0; index < inventory_.meshResourceCount(); ++index) {
        const auto& mesh = inventory_.meshes.at(index);
        if (!staticSnapshotGeometry(mesh)) return fallback();
        const auto& source = inventory_.gpu->at(index);
        shadow.add(source.vertices.buffer, source.indices.buffer, mesh.primitives.size());
        for (const auto& primitive : mesh.primitives) {
            const auto& material = mesh.materials.at(primitive.materialIndex);
            if (material.showcasePlatform > .5F) continue;
            if (!staticSnapshotMaterial(material)) return fallback();
            shadow.add(primitive.firstIndex, primitive.indexCount, primitive.materialIndex, material.doubleSided,
                       primitive.castsShadows);
            opaque.add(view_.materialFrame(skin_.motion.enabled()).features(material),
                       material.materialProfileVersion);
        }
    }
    // Include culled casters, instance ordering and the exact cascades used by shadow.vert.
    shadow.add(s.instances.size());
    for (const auto& instance : s.instances) {
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        if (pose.pose != inventory_.loadedBindPoses.at(instance.meshKey) || pose.morph[0] != 0.F ||
            pose.morph[1] != 0.F || std::signbit(pose.morph[0]) || std::signbit(pose.morph[1]))
            return fallback();
        shadow.add(instance.sourceIndex, instance.meshKey, instance.model);
    }
    shadow.add(s.shadowViewSpans.size());
    for (const auto& spans : s.shadowViewSpans)
        shadow.sequence(spans);

    const auto slot = s.frameIndex;
    opaque.add(context.renderExtent, context.sceneColorFormat, context.normalFormat, context.depthFormat,
               context.shadowSampler, context.displayMaskEnabled, settings.antiAliasing, settings.renderPath,
               settings.morphWeights, surface_.snapshotFramebuffer(slot), surface_.opaqueColor[slot].image.image,
               surface_.overlaySceneDepth[slot].image.image, surface_.overlayDepthAttachments[slot].image,
               surface_.singlePassNormal[slot].image.image, surface_.singlePassSsrResponse[slot].image.image,
               surface_.singlePassSsrAmbient[slot].image.image);
    const auto& inputs = view_.staticCamera;
    opaque.add(view_.viewMatrix, view_.samplingProjectionMatrix, inputs.view, inputs.lighting,
               inputs.face, inputs.planar, inputs.sky, inputs.referenceCamera, inputs.ssr,
               inputs.surface, inputs.skyDetail);
    if (const auto& material = settings.sky.material)
        opaque.add(material->sky, material->clouds, material->fog);
    opaque.sequence(s.visibleSpans);
    opaque.sequence(s.buffers.vertices);
    opaque.sequence(s.buffers.indices);
    opaque.sequence(lighting_.packedLights);
    // Directional lights occupy every cluster. Receiver masks and the
    // ordered GPU light records determine every entry of the four ranges.
    const auto& lights = lighting_.frameLights.lights();
    const bool directional = std::all_of(lights.begin(), lights.end(), [](const RenderLight& light) {
        return light.shape.type == LightKind::Directional;
    });
    opaque.add(directional);
    if (directional) {
        for (const auto& light : lights) {
            const auto& shape = light.shape;
            opaque.add(shape.receivers.surfaces, shape.receivers.characters,
                       shape.characterResponse.isColorBlend());
        }
    } else {
        const auto& receivers = lighting_.clusteredLightGrid->gpuReceiverData();
        opaque.sequence(receivers.headers);
        opaque.sequence(receivers.indices);
    }
    return surface_.staticDraws.prepare(slot, previous, std::move(key)).shadow;
}
} // namespace azurerender
