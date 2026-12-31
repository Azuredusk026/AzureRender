#include "app/view/InspectionControls.hpp"

#include "app/AzureRenderOptions.hpp"
#include "app/HudGeometry.hpp"
#include "app/QaProfile.hpp"
#include "app/ScenePlaybackInput.hpp"
#include "app/view/InspectionPresets.hpp"
#include "scene/SceneDescription.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Request = InspectionControls::Request;
using Bloom = DisplayPipelines::Bloom;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
bool closeFloat(float a, float b) { return std::abs(a - b) < 1.e-5F; }

void framing() {
    InspectionControls controls;
    auto& camera = controls.camera;
    RenderSettings settings;
    AzureRenderOptions options;
    options.projectFile = "project.azureproject";
    camera.follow({4, 5, 6}, {2, 3, 4});
    check(controls.start(options, settings).request == Request::None && !camera.rotating &&
          camera.position[0] == 4, "Document startup lost the viewport");
    options.portfolioMode = true;
    options.qaCamera = "full-body-front";
    const auto qa = resolveQaProfile(options);
    check(controls.start(options, settings).request == Request::Restart, "Portfolio did not restart");
    const auto request = controls.attach(options, qa, false, settings);
    const float start = camera.angle;
    camera.advance(16.F);
    check(request.centerSubject && request.pause && closeFloat(start, 4.712389F) &&
          closeFloat(camera.angle - start, 6.283185F), "Subject orbit lost its phase");
    scene::SceneDescription scene;
    check(!camera.centerSubject(scene, {}, {}), "Empty view has a subject");
    scene.resources.resize(1);
    scene.resources[0].id = "asset";
    scene.nodes.resize(3);
    scene.nodes[0].id = "hidden";
    scene.nodes[0].resourceId = "asset";
    scene.nodes[0].visible = false;
    scene.nodes[1].id = "parent";
    scene.nodes[1].translation = {10, 20, 30};
    scene.nodes[2].id = "child";
    scene.nodes[2].resourceId = "asset";
    scene.nodes[2].parentId = "parent";
    scene.nodes[2].scale = {2, 3, 1};
    check(camera.centerSubject(scene, {0, -1, 1}, {2, 3, 3}) &&
          camera.target == ViewNavigation::Point{12, 23, 32} &&
          closeFloat(camera.position[1], 24.06F) && closeFloat(camera.position[2], 35.55F), "Incorrect world-space center");
    camera.overrideViewport({0, 3, 5}, {});
    check(!camera.rotating && camera.angle > start, "Editing changed model rotation");
    camera.follow({}, {});
    check(!camera.rotating && camera.angle == 0, "Runtime pose retained model rotation");

    options.qaCamera = "lighting-sweep";
    const auto sweep = controls.attach(options, resolveQaProfile(options), true, settings);
    check(!sweep.pause && !sweep.centerSubject && camera.rotating && closeFloat(camera.speed, .60F), "Sweep playback");
    settings.sceneType = SceneType::Sample;
    check(controls.key(GLFW_KEY_6, GLFW_PRESS, settings).request == Request::Restart &&
          camera.angle == 0 && closeFloat(camera.speed, .20F), "Generic orbit");
}

void keys() {
    InspectionControls input;
    RenderSettings s;
    const auto press = [&](int k, int action = GLFW_PRESS) { return input.key(k, action, s); };
    for (int i = 0; i < 4; ++i) {
        press(GLFW_KEY_1 + i);
        check(!input.camera.rotating && closeFloat(input.camera.angle, (.25F + .5F * i) * 3.14159265F), "Angle");
    }
    press(GLFW_KEY_5);
    check(input.camera.position == kFaceView.position && input.camera.target == kFaceView.target &&
          input.camera.angle == kFaceView.angle, "Shared face camera");
    press(GLFW_KEY_LEFT, GLFW_REPEAT);
    const float angle = input.camera.angle;
    press(GLFW_KEY_RIGHT, GLFW_RELEASE);
    check(angle == input.camera.angle && angle < kFaceView.angle, "Fine rotation");
    press(GLFW_KEY_R);
    press(GLFW_KEY_SPACE, GLFW_REPEAT);
    check(input.camera.rotating && closeFloat(input.camera.speed, .65F), "Repeated toggle");
    for (unsigned i = 1; i <= kDisplayDiagnostics.size(); ++i) {
        const auto result = press(GLFW_KEY_0);
        const auto& diagnostic = kDisplayDiagnostics[i % kDisplayDiagnostics.size()];
        check(s.diagnosticView == i % kDisplayDiagnostics.size() &&
              result.message == std::string("Diagnostic view: ") + diagnostic.name, "View order");
    }
    check(press(GLFW_KEY_F12).request == Request::Screenshot &&
          press(GLFW_KEY_F12, GLFW_REPEAT).request == Request::None, "Screenshot edge");
    check(press(GLFW_KEY_H).request == Request::HudEnabled && input.panelEnabled(), "HUD toggle");
    check(!playbackCommand(GLFW_KEY_7, GLFW_REPEAT) && !playbackCommand(GLFW_KEY_F1, GLFW_PRESS) &&
          playbackCommand(GLFW_KEY_F11, GLFW_PRESS) == ScenePlaybackBridge::Command::Restart, "Playback routing");
    for (int i = 0; i < 3; ++i) {
        press(GLFW_KEY_F1 + i);
        check(s.showcasePreset == static_cast<unsigned>(i), "Look binding");
    }
    press(GLFW_KEY_F9);
    press(GLFW_KEY_F10);
    check(!s.stylizedLightingEnabled && !s.innerOutlineEnabled, "Lighting toggles");
    for (int i = 0; i < 42; ++i) { press(GLFW_KEY_F5, GLFW_REPEAT); press(GLFW_KEY_F7, GLFW_REPEAT); }
    check(s.styleMaskStrength == 0 && s.diffuseBandThreshold == .05F, "Lower clamp");
    for (int i = 0; i < 42; ++i) { press(GLFW_KEY_F6, GLFW_REPEAT); press(GLFW_KEY_F8, GLFW_REPEAT); }
    check(s.styleMaskStrength == 2 && s.diffuseBandThreshold == .95F, "Upper clamp");
}

void capture() {
    InspectionControls controls;
    RenderSettings s;
    AzureRenderOptions options;
    options.technicalSequence = true;
    options.captureFrameLimit = 150;
    options.captureFps = 30;
    (void)controls.start(options, s);
    for (unsigned f = 0; f < 150; ++f) {
        const auto message = controls.advanceCapture(f, s);
        const auto index = f / 30;
        const auto& chapter = kTechnicalChapters[index];
        check(message.empty() == (f % 30 != 0) && controls.chapter() == index &&
              s.diagnosticView == chapter.view && controls.hud == chapter.hud, "Chapter boundary");
        check(controls.panelEnabled() == (index == 4 && f % 30 >= 10), "Panel timing");
        if (f % 30 == 0)
            check(controls.overlay().title == chapter.title && controls.overlay().fade == 1, "Chapter overlay");
    }
    options.technicalSequence = false;
    (void)controls.start(options, s);
    (void)controls.attach(options, resolveQaProfile(options), false, s);
    check(controls.advanceCapture(0, s).empty() && !controls.overlayEnabled(), "Stale chapter");

    QaProfile qa;
    qa.showcase = true;
    qa.validateOutput(s, true);
    for (unsigned i = 0; i < 3; ++i) {
        auto candidate = s;
        if (i == 1) candidate.sceneType = SceneType::Sample;
        if (i == 2) candidate.antiAliasing = 4;
        try { qa.validateOutput(candidate, i != 0); }
        catch (const std::invalid_argument&) { continue; }
        throw std::runtime_error("Invalid output accepted");
    }
    check(controls.bloom(qa, false) == Bloom::Scene && controls.bloom(qa, true) == Bloom::Isolated, "Preview");
    options.qaEffect = "bloom";
    options.qaEffectState = "disabled";
    check(controls.bloom(resolveQaProfile(options), true) == Bloom::Disabled, "Explicit disable");
    options.qaEffectState = "isolation";
    check(controls.bloom(resolveQaProfile(options), false) == Bloom::Isolated, "Isolation");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) throw std::invalid_argument("Missing look catalog");
    azurerender::loadShowcasePresetCatalog(argv[1]);
    framing();
    keys();
    capture();
    std::cout << "Verified inspection navigation, key routing and 150 chapter frames\n";
}
