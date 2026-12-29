#include "render/UniversalFrameData.hpp"
#include "render/RenderFrameContext.hpp"
#include "render/RenderViewContext.hpp"
#include "render/SceneFrameData.hpp"

namespace azurerender {
namespace {
void readSettings(const RenderSettings& source, UniversalLightData& lighting, UniversalShadowData& shadows) {
    lighting.sceneLightingEnabled = source.sceneLightingEnabled;
    lighting.localLightStrength = source.localLightStrength;
    shadows.distance = source.shadowDistance;
    shadows.settings = source.shadow;
}
} // namespace

void UniversalFrameData::update(const SceneFrameData& frame) {
    camera_.camera = frame.camera;
    camera_.featureSettings = frame.renderSettings ? frame.renderSettings->featureSettings : nullptr;
    camera_.projectionExtent = frame.projectionExtent;
    if (!camera_.projectionExtent.width || !camera_.projectionExtent.height)
        camera_.projectionExtent = {frame.swapchainWidth, frame.swapchainHeight};

    lighting_ = {};
    shadows_ = {};
    if (frame.sceneSnapshot)
        lighting_.lights = {frame.sceneSnapshot, &frame.sceneSnapshot->lights};
    hasSettings_ = frame.renderSettings != nullptr;
    if (hasSettings_) readSettings(*frame.renderSettings, lighting_, shadows_);
}

void UniversalFrameData::publish(const RenderViewContext& view, const RenderFrameContext& frame,
                                 const UniversalResourceData& resources) const {
    auto camera = camera_;
    camera.frameSlot = frame.recording.currentFrame;
    camera.renderExtent = view.renderExtent;
    camera.samples = view.rasterizationSamples;
    if (!camera.projectionExtent.width || !camera.projectionExtent.height)
        camera.projectionExtent = view.renderExtent;

    auto lighting = lighting_;
    auto shadows = shadows_;
    if (!hasSettings_ && frame.recording.renderSettings) {
        camera.featureSettings = frame.recording.renderSettings->featureSettings;
        readSettings(*frame.recording.renderSettings, lighting, shadows);
    }
    if (!lighting.lights && !view.scene.lights.empty())
        lighting.lights = std::make_shared<const std::vector<scene::SceneLightDesc>>(view.scene.lights);
    shadows.atlas = resources.shadow;
    shadows.mapSize = view.shadowMapSize;
    shadows.cascadeCount = view.shadowCascadeCount;
    shadows.filter = shadows.settings.resolve(view.mainLightShadowFilter);

    frame.blackboard.publish(universal::camera, std::move(camera));
    frame.blackboard.publish(universal::resources, resources);
    frame.blackboard.publish(universal::lighting, std::move(lighting));
    frame.blackboard.publish(universal::shadows, std::move(shadows));
}
} // namespace azurerender
