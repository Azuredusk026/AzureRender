#include "runtime/ComponentRegistry.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include "runtime/GeneratedComponents.hpp"
#include "runtime/RenderComponentRegistration.hpp"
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
    result.setPresentation("azure.transform", {"变换", "场景", {}, {}, false});
    result.setPresentation("azure.renderable", {"渲染可见性", "场景", {}, {}, false});
    result.setPresentation("azure.object-shadow", {"对象阴影", "呈现"});
    result.setPresentation("azure.rigid-body", {"刚体", "物理", {}, {"azure.character"}});
    result.setPresentation("azure.character", {"角色控制器", "物理", {}, {"azure.rigid-body"}});
    result.setPresentation("azure.hinge", {"铰链约束", "物理"});
    result.setPresentation("azure.camera", {"游戏相机", "场景"});
    result.setPresentation("azure.camera-output", {"相机输出", "场景", {"azure.camera"}});
    result.addValidation("azure.camera-output", [](const Json& value) {
        cameraOutputType(value.at("renderType").get_ref<const std::string&>(),
                         value.at("target").get_ref<const std::string&>(),
                         value.at("baseCamera").get_ref<const std::string&>());
    });
    result.setPresentation("azure.reference-camera", {"参考相机", "场景", {"azure.camera"}});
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
    result.setPresentation("azure.third-person-camera", {"第三人称相机", "场景"});
    result.setPresentation("azure.animator", {"动画播放器", "呈现"});
    result.addValidation("azure.animator", [](const Json& value) {
        static_cast<void>(morphOverridesFromJson(value.value("morphOverrides", std::string())));
        const auto expression = value.value("expression", std::string());
        if (expression.empty()) return;
        const auto document = Json::parse(expression);
        const auto times = document.find("clipLayerTimes");
        if (times != document.end()) validateAnimationClipLayerTimes(*times);
        if (times == document.end() || document.size() != 1) static_cast<void>(expressionPoseFromJson(document));
    });
    result.setPresentation("azure.audio-source", {"音频源", "呈现"});
    result.setPresentation("azure.audio-mix", {"音源混音", "呈现"});
    result.setPresentation("azure.game-ui", {"游戏界面文档", "呈现"});
    result.setPresentation("azure.screen-noise", {"单色屏幕噪声", "呈现"});
    result.setPresentation("azure.screen-frame-hold", {"场景帧保持", "呈现"});
    result.setPresentation("azure.screen-blackout", {"屏幕黑场", "呈现"});
    result.setPresentation("azure.screen-chromatic", {"屏幕色差", "呈现"});
    result.setPresentation("azure.screen-move", {"屏幕偏移", "呈现"});
    result.setPresentation("azure.screen-glitch", {"屏幕故障", "呈现"});
    result.setPresentation("azure.window-presentation", {"窗口显示设置", "呈现"});
    result.setPresentation("azure.script", {"脚本", "行为"});
    result.setPresentation("azure.interactable", {"交互目标", "应用行为"});
    result.setPresentation("azure.collectible", {"收集物", "应用行为"});
    result.setPresentation("azure.door", {"门状态", "应用行为"});
    result.setPresentation("azure.checkpoint", {"检查点", "应用行为"});
    result.setPresentation("azure.task-state", {"任务状态", "应用行为"});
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
