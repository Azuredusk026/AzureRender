#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/mesh/MeshResources.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/MotionVectorTarget.hpp"

namespace azurerender {
void CharacterSceneRenderer::recordScene(const RenderContext& context) {
    if (!context.commands || !data_->geometry.snapshot)
        throw std::logic_error("Scene recording requires a prepared frame");
    // Immediate users supply their own attachments. Use the exact same feature
    // graph as the view pipeline, without retaining cross-submission history.
    data_->surface.staticDraws.invalidate();
    RenderGraph graph;
    const auto attachment = [&](const char* name, VkImage image, VkImageView view,
                                VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
        if (!image) return graph.addResource(name);
        rhi::ImageBarrierDesc state{};
        state.image = image;
        state.aspectMask = aspect;
        return graph.importImage(name, state, view);
    };
    SceneGraphResources inputs{attachment("scene-color", context.sceneColorImages[0], context.sceneColorViews[0]),
                               attachment("scene-depth", context.sceneDepthImage, context.sceneDepthView,
                                          depthBarrierAspects(context.depthFormat)),
                               attachment("scene-normal", context.sceneColorImages[1], context.sceneColorViews[1]),
                               attachment("shadow-map", context.shadowImage, context.shadowImageView,
                                          depthBarrierAspects(context.shadowFormat))};
    if (context.displayMaskEnabled)
        inputs.displayMask = attachment("display-mask", context.sceneColorImages[2], context.sceneColorViews[2]);
    if (const auto* motion = context.motionOutput) {
        inputs.motion = attachment("motion", motion->image().image, motion->view());
        inputs.motionSurfaceDepth =
            attachment("motion-depth", motion->surfaceDepthImage().image, motion->surfaceDepthView());
    }
    registerPasses(graph, inputs, context);
    std::string error;
    if (!graph.compile(error)) throw std::logic_error(error);
    graph.execute(context.commands, {}, true);
}

} // namespace azurerender
