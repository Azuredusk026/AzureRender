#include "app/view/InspectionControls.hpp"

#include "app/QaProfile.hpp"
#include "app/view/InspectionPresets.hpp"

#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <algorithm>

namespace azurerender {
const char* InspectionControls::help() noexcept {
    return "Controls: Space pause/resume, R auto rotate, "
        "1/2/3/4 full-body angles, 5 face close-up, "
        "6 portfolio orbit, "
        "Left/Right fine rotate, "
        "F1/F2/F3 showcase presets, "
        "F4 animation pause/resume, F11 animation restart, "
        "7/8 previous/next animation, 9 timeline status, "
        "0 diagnostic view, "
        "H HUD, "
        "F10 inner outlines, "
        "F9 style toggle, F7/F8 mask strength, "
        "F5/F6 band threshold, "
        "F12 screenshot";
}

InspectionControls::Change InspectionControls::key(int code, int action, RenderSettings& settings) {
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return {};
    // Only continuous adjustments accept keyboard auto-repeat.
    switch (code) {
    case GLFW_KEY_LEFT:
    case GLFW_KEY_RIGHT:
        camera.step(code == GLFW_KEY_LEFT ? -1 : 1);
        return {};
    case GLFW_KEY_F5:
    case GLFW_KEY_F6:
        settings.diffuseBandThreshold = std::clamp(
            settings.diffuseBandThreshold + (code == GLFW_KEY_F5 ? -.05F : .05F), .05F, .95F);
        return {Request::None, "Diffuse band threshold: " + std::to_string(settings.diffuseBandThreshold)};
    case GLFW_KEY_F7:
    case GLFW_KEY_F8:
        settings.styleMaskStrength = std::clamp(
            settings.styleMaskStrength + (code == GLFW_KEY_F7 ? -.1F : .1F), 0.F, 2.F);
        return {Request::None, "Style mask strength: " + std::to_string(settings.styleMaskStrength)};
    }
    if (action != GLFW_PRESS) return {};
    const auto toggle = [](const char* label, bool& flag) -> Change {
        flag = !flag;
        return {Request::None, std::string(label) + (flag ? "on" : "off")};
    };
    switch (code) {
    case GLFW_KEY_SPACE:
        camera.rotating = !camera.rotating;
        return {Request::None, camera.rotating ? "Auto rotate: on" : "Auto rotate: paused"};
    case GLFW_KEY_R:
        camera.resetRotation();
        return {Request::None, "Auto rotate: on (standard speed)"};
    case GLFW_KEY_1:
    case GLFW_KEY_2:
    case GLFW_KEY_3:
    case GLFW_KEY_4:
        camera.quarterTurn(static_cast<std::uint32_t>(code - GLFW_KEY_1));
        return {Request::None, "Angle preset: " + std::to_string(code - GLFW_KEY_0)};
    case GLFW_KEY_5:
        camera.resetRotation();
        camera.frame(kFaceView);
        return {Request::None, "View preset: 5 (face close-up)"};
    case GLFW_KEY_6:
        return portfolio(settings);
    case GLFW_KEY_0:
        settings.diagnosticView = (settings.diagnosticView + 1U) %
            static_cast<std::uint32_t>(kDisplayDiagnostics.size());
        return {Request::None, std::string("Diagnostic view: ") + kDisplayDiagnostics[settings.diagnosticView].name};
    case GLFW_KEY_H:
        hud = !hud;
        return {hud ? Request::HudEnabled : Request::None, hud ? "HUD: on" : "HUD: off"};
    case GLFW_KEY_F12:
        return {Request::Screenshot, "Screenshot requested"};
    case GLFW_KEY_F1:
    case GLFW_KEY_F2:
    case GLFW_KEY_F3: {
        const auto index = static_cast<std::uint32_t>(code - GLFW_KEY_F1);
        applyShowcasePresetLook(settings, index);
        return {Request::None, "Showcase preset: " + std::to_string(index + 1) + " (" +
            std::string(showcasePresetName(settings.showcasePreset)) + ")"};
    }
    case GLFW_KEY_F10:
        return toggle("Inner outlines: ", settings.innerOutlineEnabled);
    case GLFW_KEY_F9:
        return toggle("Stylized lighting: ", settings.stylizedLightingEnabled);
    default:
        return {};
    }
}
} // namespace azurerender
