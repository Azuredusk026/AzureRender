#include "runtime/ComponentRegistry.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include "runtime/GeneratedComponents.hpp"
#include "runtime/RenderComponentRegistration.hpp"
#include "runtime/StoryDirector.hpp"
#include "runtime/VolumeComponents.hpp"
#include "runtime/camera/GameCameraService.hpp"
#include "runtime/physics/PhysicsDescriptors.hpp"
#include "animation/ExpressionPose.hpp"
#include "render/ReferenceCameraCalibration.hpp"

namespace azurerender {
ComponentRegistry makeRuntimeComponentRegistry() {
    ComponentRegistry result(reflection::makeRuntimeRegistry());
    registerGeneratedComponents(result);
    registerRenderComponents(result);
    registerBuiltinVolumes(result);
    using Director = game::StoryDirector;
    result.registerComponent<Director>(reflection::reflectedType<Director>(Director::type, 1, {
        reflection::withReference(reflection::property("storyAsset", "Story Asset", &Director::storyAsset, 0, 0),
                                  "asset", {"lua-data"}),
        reflection::property("playOnAwake", "Play On Awake", &Director::playOnAwake, 0, 1),
        reflection::withMetadata(reflection::property("entryNode", "Entry Node", &Director::entryNode, 0, 0),
                                 "Narrative", "Leave blank to use the story's entry node.", false, true),
        reflection::property("enabled", "Enabled", &Director::enabled, 0, 1)
    }));
    result.setPresentation(Director::type, {"Story Director", "Narrative"});
    result.addValidation(Director::type, [](const Json& data) {
        const auto entry = data.value("entryNode", "");
        const auto asset = data.value("storyAsset", "");
        if (entry.size() > 256 || entry.find('\0') != entry.npos ||
            asset.size() > 4096 || asset.find('\0') != asset.npos ||
            (asset.find(":/") != asset.npos && asset.rfind("assets:/", 0) != 0))
            throw std::invalid_argument("Invalid Story Director asset or entry node");
    });
    result.setPresentation("azure.transform", {"Transform", "General", {}, {}, false});
    result.setPresentation("azure.renderable", {"Mesh Renderer", "Rendering", {}, {}, false});
    result.setPresentation("azure.object-shadow", {"Object Shadow", "Rendering"});
    result.setPresentation("azure.rigid-body", {"Rigidbody", "Physics", {}, {"azure.character"}});
    result.setPresentation("azure.character", {"Character Controller", "Physics", {}, {"azure.rigid-body"}});
    result.setPresentation("azure.hinge", {"Hinge Joint", "Physics"});
    result.setPresentation("azure.camera", {"Camera", "Rendering"});
    result.setPresentation("azure.camera-output", {"Camera Output", "Rendering", {"azure.camera"}});
    result.addValidation("azure.camera-output", [](const Json& value) {
        cameraOutputType(value.at("renderType").get_ref<const std::string&>(),
                         value.at("target").get_ref<const std::string&>(),
                         value.at("baseCamera").get_ref<const std::string&>());
    });
    result.setPresentation("azure.reference-camera", {"Reference Camera", "Rendering", {"azure.camera"}});
    result.addValidation("azure.reference-camera", [](const Json& value) {
        const auto name = value.at("view").get<std::string>();
        if (name.size() > 64 || (value.at("enabled").get<bool>() && name.empty()))
            throw std::invalid_argument("Enabled reference camera requires a view name of 1..64 bytes");
        validateReferenceCameraPose({value.at("anchorPosition").get<std::array<float, 3>>(),
                                     value.at("anchorRight").get<std::array<float, 3>>(),
                                     value.at("anchorUp").get<std::array<float, 3>>(),
                                     value.at("anchorBack").get<std::array<float, 3>>()});
    });
    result.addValidation("azure.camera", [](const Json& value) {
        if (value.at("nearPlane").get<float>() >= value.at("farPlane").get<float>())
            throw std::invalid_argument("Camera requires near < far");
    });
    result.setPresentation("azure.third-person-camera", {"Third Person Camera", "Rendering"});
    result.setPresentation("azure.animator", {"Animator", "Animation"});
    result.addValidation("azure.animator", [](const Json& value) {
        static_cast<void>(morphOverridesFromJson(value.value("morphOverrides", std::string())));
        const auto expression = value.value("expression", std::string());
        if (expression.empty()) return;
        const auto document = Json::parse(expression);
        const auto times = document.find("clipLayerTimes");
        if (times != document.end()) validateAnimationClipLayerTimes(*times);
        if (times == document.end() || document.size() != 1) static_cast<void>(expressionPoseFromJson(document));
    });
    result.setPresentation("azure.audio-source", {"Audio Source", "Audio"});
    result.setPresentation("azure.audio-mix", {"Audio Mixer Routing", "Audio"});
    result.setPresentation("azure.game-ui", {"UI Document", "UI"});
    result.setPresentation("azure.screen-noise", {"Monochrome Noise", "Effects/Screen Effects"});
    result.setPresentation("azure.screen-frame-hold", {"Frame Hold", "Effects/Screen Effects"});
    result.setPresentation("azure.screen-blackout", {"Blackout", "Effects/Screen Effects"});
    result.setPresentation("azure.screen-chromatic", {"Chromatic Aberration", "Effects/Screen Effects"});
    result.setPresentation("azure.screen-move", {"Screen Offset", "Effects/Screen Effects"});
    result.setPresentation("azure.screen-glitch", {"Glitch", "Effects/Screen Effects"});
    result.setPresentation("azure.scene-sampling", {"Scene Sampling", "Rendering"});
    result.setPresentation("azure.window-presentation", {"Window Presentation", "Rendering"});
    result.setPresentation("azure.script", {"Script (Lua / C#)", "Scripts"});
    result.setPresentation("azure.interactable", {"Interactable", "Gameplay"});
    result.addValidation("azure.rigid-body", [](const Json& value) {
        game::RigidBody body;
        body.shape = value.at("shape");
        body.radius = value.at("radius");
        body.halfHeight = value.at("halfHeight");
        body.halfExtent = value.at("halfExtent");
        body.dynamic = value.at("dynamic");
        body.kinematic = value.at("kinematic");
        body.trigger = value.at("trigger");
        body.mesh = value.at("mesh");
        validateRigidBody(body);
    });
    result.addValidation("azure.hinge", [](const Json& value) {
        game::Hinge hinge;
        hinge.bodyA = value.at("bodyA");
        hinge.bodyB = value.at("bodyB");
        hinge.axis = value.at("axis");
        hinge.normal = value.at("normal");
        hinge.anchorA = value.at("anchorA");
        hinge.anchorB = value.at("anchorB");
        hinge.minimumAngle = value.at("minimumAngle");
        hinge.maximumAngle = value.at("maximumAngle");
        validateHinge(hinge, false);
    });
    return result;
}
ComponentRegistry& runtimeComponentRegistry() {
    static auto registry = makeRuntimeComponentRegistry();
    return registry;
}
} // namespace azurerender
