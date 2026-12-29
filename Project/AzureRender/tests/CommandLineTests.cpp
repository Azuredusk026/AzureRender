#include "scenes/BlackholeSettings.hpp"
#include "app/CommandLine.hpp"
#include "app/QaIsolation.hpp"
#include "app/QaProfile.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using azurerender::CommandLineError;
using azurerender::CommandLineErrorCode;

void require(const bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void expectError(
    const CommandLineErrorCode expected,
    const std::string& option,
    const std::initializer_list<const char*> arguments) {
    try {
        std::vector<std::string> values;
        for (const char* argument : arguments) values.emplace_back(argument);
        (void)azurerender::parseCommandLine(values);
        throw std::runtime_error("Expected command-line parsing to fail");
    } catch (const CommandLineError& error) {
        require(error.code() == expected, "Unexpected command-line error code");
        require(error.option() == option, "Unexpected command-line error option");
    }
}

void checkRenderGraphReport() {
    using namespace azurerender;
    require(parseCommandLine({}).options.renderGraphOutput.empty(), "Graph export must be opt-in");
    const auto parsed = parseCommandLine({"--render-graph-output", "view graph.json"});
    require(parsed.options.renderGraphOutput == "view graph.json" && !parsed.options.gpuTimingEnabled,
            "Graph output must be independent from timing");
    require(parseCommandLine({"--render-graph-output", "view graph.json"}, parsed.options)
                .options.renderGraphOutput == parsed.options.renderGraphOutput,
            "A second parse after loading a scene must preserve the graph option");
    require(std::string(commandLineHelp()).find("--render-graph-output") != std::string::npos,
            "Graph output must appear in help");
    expectError(CommandLineErrorCode::MissingValue, "--render-graph-output", {"--render-graph-output"});
    expectError(CommandLineErrorCode::MissingValue, "--render-graph-output", {"--render-graph-output", ""});
    expectError(CommandLineErrorCode::InvalidCombination, "--render-graph-output",
                {"--render-graph-output", "a.json", "--render-graph-output", "b.json"});
    expectError(CommandLineErrorCode::InvalidCombination, "--render-graph-output",
                {"--gpu-timing-output", "a.json", "--render-graph-output", "./a.json"});
    expectError(CommandLineErrorCode::InvalidCombination, "--render-graph-output",
                {"--render-graph-output", "a.json", "--runtime-report", "a.json"});
}

void checkSceneExtensions() {
    using namespace azurerender;
    const auto defaults = blackholeSettings(parseCommandLine({}).options.renderSettings.sceneSettings);
    require(defaults.quality == BlackholeQuality::Cinematic && defaults.camera == BlackholeCamera::Front,
        "Default scene options changed");
    for (unsigned q = 0; q != 3; ++q) {
        for (unsigned c = 0; c != 5; ++c) {
            const auto quality = static_cast<BlackholeQuality>(q);
            const auto camera = static_cast<BlackholeCamera>(c);
            const auto parsed = parseCommandLine({"--blackhole-quality", std::string(blackholeQualityName(quality)),
                "--blackhole-camera", std::string(blackholeCameraName(camera))});
            const auto value = blackholeSettings(parsed.options.renderSettings.sceneSettings);
            require(value.quality == quality && value.camera == camera, "Legacy option mapping changed");
        }
    }
    expectError(CommandLineErrorCode::InvalidValue, "--blackhole-camera", {"--blackhole-camera", "side"});
    expectError(CommandLineErrorCode::MissingValue, "--blackhole-quality", {"--blackhole-quality"});
    expectError(CommandLineErrorCode::MissingValue, "--blackhole-camera", {"--blackhole-camera"});
    require(std::string(commandLineHelp()).find("--blackhole-camera front|orbit-left|high|close|over-shoulder")
            != std::string::npos && std::string(commandLineUsage()).find("--blackhole-quality") != std::string::npos,
        "Registered options must appear in help and usage");

    auto registry = builtinSceneSettings();
    const SceneOption probe{"previewGrid", "--preview-grid", {"off", "fine", "coarse"}, 0, 7, {}, {}};
    registry.add(probe);
    const auto parsed = parseCommandLine({"--preview-grid", "coarse", "--blackhole-quality", "balanced"}, {}, registry);
    const auto& state = parsed.options.renderSettings.sceneSettings;
    registry.validate(state);
    require(probe.read(state) == 2 && blackholeSettings(state).quality == BlackholeQuality::Balanced,
        "Independent extensions must coexist");
    auto copy = state;
    registry.migrate(copy, 6);
    require(probe.read(copy) == 0 && probe.read(state) == 2
            && blackholeSettings(copy).quality == BlackholeQuality::Balanced, "Independent migration and copy");
    expectError(CommandLineErrorCode::UnknownOption, "--preview-grid", {"--preview-grid", "fine"});
    auto collision = registry;
    collision.add({"shadowHelp", "--help", {"off", "on"}, 0, 1, {}, {}});
    try {
        (void)parseCommandLine({"--help"}, {}, collision);
        throw std::runtime_error("An extension must not shadow a host command");
    } catch (const CommandLineError& error) {
        require(error.code() == CommandLineErrorCode::InvalidCombination && error.option() == "--help",
            "Report the conflicting option");
    }
    const auto invalid = [](auto action) {
        try { action(); } catch (const std::invalid_argument&) { return true; }
        return false;
    };
    require(invalid([&]{ registry.add(probe); }), "Duplicate registration");
    require(invalid([&]{ registry.add({"invalid", "--invalid", {"same", "same"}, 0, 1, {}, {}}); }),
        "Duplicate option value");
    require(invalid([&]{ registry.add({"invalid", "--invalid", {"first"}, 1, 1, {}, {}}); }),
        "Out-of-range default");
    require(invalid([&]{ builtinSceneSettings().validate(state); }), "Unregistered state must be diagnosed");
    require(invalid([&]{ probe.write(copy, 3); }) && probe.read(copy) == 0, "Rejected write changed state");
    require(invalid([&]{ setBlackholeSettings(copy, {BlackholeQuality::Performance, static_cast<BlackholeCamera>(9)}); })
            && blackholeSettings(copy).quality == BlackholeQuality::Balanced, "Rejected typed write changed state");
}

void checkQaProfile() {
    using namespace azurerender;
    const auto profile = [](const std::vector<std::string>& args) {
        // The returned view must outlive the arguments and parsed options.
        return resolveQaProfile(parseCommandLine(args).options);
    };
    const auto off = profile({});
    require(!off.enabled && !off.renderPath && off.camera.name == "none" && off.light.name == "current"
            && off.effect.name == "none" && off.isolationName() == "beauty" && off.effectEnabled(),
            "Idle captures must keep the neutral report");
    const auto dynamic = profile({"--render-path", "dynamic"});
    require(!dynamic.enabled && dynamic.renderPath == RenderSettings::RenderPath::DynamicRendering,
            "A render path must not activate diagnostic camera or lighting");
    require(profile({"--render-path", "traditional"}).renderPath == RenderSettings::RenderPath::Traditional
            && profile({"--render-path", "subpasses"}).renderPath == RenderSettings::RenderPath::Subpasses,
            "Explicit render paths must keep their execution model");
    const auto animate = profile({"--qa-animation"});
    require(animate.enabled && animate.camera.framing == QaFraming::Subject
            && animate.camera.name == "full-body-front" && animate.light.name == "stylized-key",
            "Animation diagnostics require the default subject view");
    const auto scene = profile({"--qa-camera", "scene", "--qa-light", "scene"});
    require(scene.enabled && scene.camera.framing == QaFraming::Scene && scene.light.look == 0,
            "Scene diagnostics must preserve the authored view");
    require(profile({"--qa-camera", "lighting-sweep"}).camera.framing == QaFraming::Sweep,
            "The lighting sweep requires a rotating camera");

    constexpr float pi = 3.14159265358979323846F;
    const struct { const char* name; float turn; } angles[] = {
        {"face-front", .25F}, {"face-three-quarter", .40F}, {"face-three-quarter-left", .40F},
        {"face-three-quarter-right", .10F}, {"face-side-left", .75F}, {"face-side-right", -.25F},
        {"back-detail", 1.25F},
    };
    for (const auto& [name, turn] : angles) {
        const auto camera = profile({"--qa-camera", name}).camera;
        require(camera.name == name && camera.framing == QaFraming::Fixed && camera.angle == pi * turn,
                "Fixed camera name or angle changed");
        const bool back = camera.name == "back-detail";
        require(camera.position[2] == (back ? 1.72F : 1.046F) && camera.target[1] == (back ? .38F : .82F),
                "Fixed camera pose changed");
    }
    unsigned look = 0;
    for (const char* name : {"stylized-key", "neutral-material", "specular-rim", "rear-emissive"}) {
        require(profile({"--qa-light", name}).light.look == ++look, "Wrong light preset");
    }
    const struct { const char* name; unsigned mode; unsigned view; } effects[] = {
        {"toon", 2, 0}, {"shadow", 3, 0}, {"hair-kk", 4, 0}, {"rim", 5, 0}, {"specular", 6, 0},
        {"emissive", 7, 0}, {"outline", 0, 2}, {"face-sdf", 13, 0}, {"overlay", 14, 0}, {"bloom", 15, 0},
    };
    unsigned effectMode = 0;
    for (const auto& [name, mode, view] : effects) {
        const auto isolated = profile({"--qa-effect", name, "--qa-effect-state", "isolation",
                                       "--qa-isolation", "ao"});
        require(isolated.effect.mode == ++effectMode && isolated.effectEnabled() && isolated.isolationName() == name
                && isolated.view.shaderMode == mode && isolated.view.postProcessView == view
                && !isolated.view.excludeViewFog, "Effect isolation must override the requested view");
    }
    const auto disabled = profile({"--qa-effect", "bloom", "--qa-effect-state", "disabled", "--qa-isolation", "ao"});
    require(!disabled.effectEnabled() && disabled.view.excludeViewFog && disabled.isolationName() == "ao",
            "Disabling bloom must preserve the explicit surface measurement");
    const auto composite = profile({"--qa-isolation", "pre-grade", "--qa-exposure", "-1"});
    RenderSettings settings;
    settings.bloom.enabled = true;
    settings.grade.exposureEv = 3;
    composite.applyFrame(settings);
    require(composite.view.preGradeComposite && settings.bloom.enabled && settings.grade.exposureEv == -1
            && !settings.grade.toneMappingEnabled, "Pre-grade output must preserve the composite");
    disabled.applyFrame(settings);
    require(!settings.bloom.enabled && settings.grade.exposureEv == 0, "Surface measurements must bypass bloom");
    settings = {};
    settings.grade.exposureEv = 2;
    scene.applyFrame(settings);
    require(settings.grade.exposureEv == 2, "Scene color grading must survive beauty capture");
    const auto shadow = profile({"--qa-light", "scene", "--qa-effect", "shadow", "--qa-effect-state", "isolation"});
    shadow.applyLook(settings, RenderSettings{});
    require(!settings.innerOutlineEnabled && !settings.silhouetteOutlineEnabled
            && !settings.characterPresentation.backgroundEnabled, "Shadow isolation must exclude presentation");
    const auto outline = profile({"--qa-light", "scene", "--qa-effect", "outline", "--qa-effect-state", "isolation"});
    outline.applyLook(settings, RenderSettings{});
    require(settings.diagnosticView == 2 && settings.innerOutlineEnabled && settings.silhouetteOutlineEnabled,
            "Outline isolation must select the post-process view");
    dynamic.applyLook(settings, RenderSettings{});
    require(settings.renderPath == RenderSettings::RenderPath::DynamicRendering && settings.diagnosticView == 2,
            "An independent render path cannot rewrite visualization settings");
    expectError(CommandLineErrorCode::InvalidValue, "--qa-effect", {"--qa-effect", "none"});
    expectError(CommandLineErrorCode::InvalidValue, "--qa-light", {"--qa-light", "current"});
    expectError(CommandLineErrorCode::InvalidValue, "--qa-camera", {"--qa-camera", "none"});
    expectError(CommandLineErrorCode::InvalidValue, "--render-path", {"--render-path", "none"});
}

void checkTimingAndExposure() {
    for (const auto& view : azurerender::kQaIsolationViews) {
        require(azurerender::findQaIsolation(view.name) == &view, "Duplicate QA view name");
        require(azurerender::parseCommandLine({"--qa-isolation", std::string(view.name)}).options.qaIsolation == view.name,
                "Registered QA view must be accepted");
    }
    require(azurerender::findQaIsolation("ao")->shaderMode == 24
            && azurerender::findQaIsolation("indirect-irradiance")->shaderMode == 25,
            "Material diagnostics must match the fragment shader");
    require(azurerender::parseCommandLine({"--qa-isolation","indirect-irradiance","--qa-exposure","-2"}).options.qaExposureEv == -2.F,
            "Incident lighting supports diagnostic exposure");
    const auto* preGrade = azurerender::findQaIsolation("pre-grade");
    require(preGrade && preGrade->preGradeComposite && preGrade->shaderMode == 0
            && preGrade->postProcessView == 0 && !preGrade->excludeViewFog
            && !azurerender::findQaIsolation("beauty")->preGradeComposite,
            "Pre-grade capture retains the scene and bypasses grading only on request");
    require(azurerender::parseCommandLine({"--qa-isolation","pre-grade","--qa-exposure","-3"}).options.qaExposureEv == -3.F,
            "Pre-grade RGB allows an exposure bracket");
    expectError(CommandLineErrorCode::InvalidValue, "--qa-isolation", {"--qa-isolation","pre-grade-extra"});
    expectError(CommandLineErrorCode::InvalidCombination, "--qa-exposure", {"--qa-isolation","ao","--qa-exposure","1"});
    expectError(CommandLineErrorCode::InvalidValue, "--qa-isolation", {"--qa-isolation","indirect-irradiance-extra"});
    require(azurerender::parseCommandLine({"--headless", "--game-ui-scale", "1.5"}).options.gameUiScale == 1.5F,
            "Offscreen replay retains explicit UI density");
    expectError(CommandLineErrorCode::InvalidValue, "--game-ui-scale", {"--game-ui-scale", "0"});
    require(!azurerender::parseCommandLine({}).options.gpuPassTimingEnabled,"Pass timing defaults off");
    require(!azurerender::parseCommandLine({}).options.presentTimingEnabled,"Present timing defaults off");
    expectError(CommandLineErrorCode::InvalidCombination,"--present-timing",{"--present-timing"});
    const auto presentTiming=azurerender::parseCommandLine({"--present-timing","--gpu-timing-output","times.json"});
    require(presentTiming.options.presentTimingEnabled && presentTiming.options.gpuTimingEnabled,
            "Present timing extends the frame report");
    const auto passTiming=azurerender::parseCommandLine({"--gpu-pass-timing"});
    require(passTiming.options.gpuPassTimingEnabled&&passTiming.options.gpuTimingEnabled,"Pass timing implies core timing");
    require(!azurerender::parseCommandLine({}).options.qaDisableSurfaceRadianceReuse,"Radiance diagnostic defaults to off");
    require(azurerender::parseCommandLine({"--qa-disable-surface-radiance"}).options.qaDisableSurfaceRadianceReuse,"Explicit complete shading control is preserved");
    require(std::string(azurerender::commandLineHelp()).find("--qa-disable-surface-radiance")!=std::string::npos,"Radiance control is documented");
    require(azurerender::parseCommandLine({"--qa-isolation","hair-kk","--qa-exposure","-4"}).options.qaIsolation=="hair-kk",
        "Component isolation accepts explicit diagnostic exposure");
    require(azurerender::parseCommandLine({"--qa-isolation","hair-kk","--qa-exposure","-4"}).options.qaExposureEv==-4.F,
        "Diagnostic exposure retains its signed EV value");
    require(azurerender::parseCommandLine({
        "--qa-presentation", "showcase", "--qa-isolation", "albedo",
        "--capture-dir", "frames", "--capture-frames", "1"
    }).options.qaShowcasePresentation, "Showcase capture retains authored presentation");
    expectError(CommandLineErrorCode::InvalidValue, "--qa-presentation", {
        "--qa-presentation", "missing", "--qa-isolation", "albedo",
        "--capture-dir", "frames", "--capture-frames", "1"});
    expectError(CommandLineErrorCode::InvalidCombination, "--qa-presentation", {
        "--qa-presentation", "showcase", "--qa-isolation", "albedo", "--qa-exposure", "-1",
        "--capture-dir", "frames", "--capture-frames", "1"});
    expectError(CommandLineErrorCode::InvalidCombination, "--qa-presentation", {
        "--qa-presentation", "showcase", "--qa-isolation", "albedo"});
    expectError(CommandLineErrorCode::InvalidCombination, "--qa-presentation", {
        "--qa-presentation", "showcase", "--qa-isolation", "albedo", "--project", "game.azureproject",
        "--capture-dir", "frames", "--capture-frames", "1"});
    require(!azurerender::parseCommandLine({}).options.qaExposureEv,"Default diagnostic exposure remains implicit zero EV");
    require(azurerender::parseCommandLine({"--qa-isolation","rim","--qa-exposure","0"}).options.qaExposureEv==0.F,
        "Explicit zero diagnostic exposure is preserved");
    require(azurerender::parseCommandLine({"--qa-isolation","specular","--qa-exposure","-8"}).options.qaExposureEv==-8.F
        &&azurerender::parseCommandLine({"--qa-isolation","reflection","--qa-exposure","8"}).options.qaExposureEv==8.F,
        "Both diagnostic exposure endpoints are accepted");
    expectError(CommandLineErrorCode::MissingValue,"--qa-exposure",{"--qa-isolation","hair-kk","--qa-exposure"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-exposure",{"--qa-isolation","hair-kk","--qa-exposure","nan"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-exposure",{"--qa-isolation","hair-kk","--qa-exposure","9"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-exposure",{"--qa-isolation","rim","--qa-exposure","-8.01"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-exposure",{"--qa-isolation","rim","--qa-exposure","inf"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-exposure",{"--qa-exposure","-4"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-exposure",{"--qa-isolation","beauty","--qa-exposure","-4"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-exposure",{"--qa-isolation","world-normal","--qa-exposure","-4"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-exposure",{"--qa-isolation","hair-kk","--qa-effect","rim","--qa-effect-state","isolation","--qa-exposure","-4"});
}

void checkProjectOptions() {
    require(azurerender::parseCommandLine({"--anti-aliasing","multisample"}).options.renderSettings.antiAliasing==4,
        "Four-sample quality uses the production command line");
    require(azurerender::parseCommandLine({"--anti-aliasing","temporal"}).options.renderSettings.antiAliasing==3,
        "Native temporal sampling is available through the production command line");
    const auto projectPath = std::filesystem::absolute(std::filesystem::u8path(u8"用户项目/示例工程.azureproject")).u8string();
    const auto directProject = azurerender::parseCommandLine({"--project", projectPath});
    require(directProject.options.editorMode && directProject.options.projectFile == projectPath,
        "Project shortcut must enter editor and preserve Unicode paths");
    static_cast<void>(azurerender::parseCommandLine({"--editor-project","project.azureproject","--editor-close-policy","discard"}));
    expectError(CommandLineErrorCode::InvalidValue,"--editor-close-policy",{"--editor-project","project.azureproject","--editor-close-policy","invalid"});
    const auto development=azurerender::parseCommandLine({"--shader-reload","Shader config with spaces.json","--preview-views","Views with spaces.json"});
    require(development.options.shaderReloadConfig=="Shader config with spaces.json" && development.options.previewViews=="Views with spaces.json",
        "Developer configuration paths must preserve their bytes");
    const auto ai=azurerender::parseCommandLine({"--editor-project","project.azureproject","--ai-python","Python with spaces/python.exe","--ai-config","model config.json"});
    require(ai.options.aiPython=="Python with spaces/python.exe"&&ai.options.aiConfig=="model config.json","Model tool arguments must preserve paths");
    expectError(CommandLineErrorCode::InvalidCombination,"--ai-config",{"--ai-config","config.json"});
    expectError(CommandLineErrorCode::InvalidCombination,"--ai-config/--ai-fixture",{"--editor-project","project.azureproject","--ai-config","config.json","--ai-fixture","fixed.json"});
    const auto settings=azurerender::parseCommandLine({"--set","render.exposure=1.25","--settings-file","user settings.json","--default-settings","defaults.json","--project-settings","project.json"});
    require(settings.options.settingOverrides.at("render.exposure")==1.25,"Typed setting value parsed");
    require(settings.options.settingsFile=="user settings.json","Setting path preserved");
    expectError(CommandLineErrorCode::InvalidValue,"--set",{"--set","missing-equals"});
    expectError(CommandLineErrorCode::InvalidValue,"--set",{"--set","render.exposure=nan"});
}

void checkCameraDiagnostics() {
    const auto diagnostics=azurerender::parseCommandLine({"--qa-disable-face-culling", "--qa-disable-depth-test"});
    require(diagnostics.options.qaDisableFaceCulling && diagnostics.options.qaDisableDepthTest,
        "Independent material face and depth diagnostics must be accepted");
    require(azurerender::parseCommandLine({"--qa-light-scan"}).options.qaLightScan,
            "Fixed-camera light scanning must be accepted");
    require(azurerender::parseCommandLine({"--qa-isolation", "brow-mask"}).options.qaIsolation == "brow-mask",
            "Eyebrow region mask must be accepted");
    for (const char* camera : {"face-three-quarter-left", "face-three-quarter-right",
                              "face-side-left", "face-side-right"}) {
        require(azurerender::parseCommandLine({"--qa-camera", camera}).options.qaCamera == camera,
                "Character inspection camera must be accepted");
    }
    const auto sceneDiagnostic=azurerender::parseCommandLine({"--qa-camera","scene","--qa-light","scene","--qa-isolation","beauty"});
    require(sceneDiagnostic.options.qaCamera=="scene" && sceneDiagnostic.options.qaLight=="scene",
            "Authored scene diagnostics must preserve camera and light selection");
    require(!sceneDiagnostic.options.qaCameraPose,"Authored scene camera is the default");
    const auto pose = azurerender::parseCommandLine(
        {"--qa-camera","scene","--qa-light","scene","--qa-camera-pose","2","3","-4","0","1","-5","40"}).options.qaCameraPose;
    require(pose && pose->position==std::array<float,3>{2,3,-4} && pose->target==std::array<float,3>{0,1,-5}
            && std::abs(pose->fov-0.6981317F)<1e-6F,"Explicit camera pose preserves world coordinates and FOV");
    require(pose->intent == azurerender::CameraViewIntent::ExplicitOverride,
            "Copying a diagnostic pose must preserve its source");
    expectError(CommandLineErrorCode::MissingValue,"--qa-camera-pose",{"--qa-camera","scene","--qa-camera-pose","0","1"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-camera-pose",
        {"--qa-camera","scene","--qa-camera-pose","0","1","nan","0","0","1","45"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-camera-pose",
        {"--qa-camera","scene","--qa-camera-pose","0","1","0","0","0","0","45"});
    expectError(CommandLineErrorCode::InvalidValue,"--qa-camera-pose",
        {"--qa-camera","scene","--qa-camera-pose","0","1","0","0","0","1","180"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-camera-pose",
        {"--qa-camera","face-front","--qa-camera-pose","0","1","0","0","0","1","45"});
    expectError(CommandLineErrorCode::InvalidCombination,"--qa-camera-pose",
        {"--project","example.azureproject","--qa-camera","scene","--qa-camera-pose","0","1","0","0","0","1","45"});
    for(const char* view:{"roughness","metallic","direct-specular","reflection","shaded-normal","object-shadow-visibility"})
        require(azurerender::parseCommandLine({"--qa-isolation",view}).options.qaIsolation==view,
                "Surface and lighting components must be selectable independently");
}

void checkRendererDefaults() {
    const auto defaults = azurerender::parseCommandLine({});
    require(!defaults.options.pipelineInspectionDisabled,
            "Supported pipeline inspection must default to enabled");
    require(!azurerender::parseCommandLine({}).options.pipelineStatistics,
            "Compile statistics must be opt-in");
    require(azurerender::parseCommandLine({"--pipeline-statistics"}).options.pipelineStatistics,
            "Compile statistics flag must be preserved");
    require(azurerender::parseCommandLine({"--disable-pipeline-inspection"}).options.pipelineInspectionDisabled,
            "Pipeline inspection diagnostic switch was not parsed");
    require(!defaults.options.visibilityPrototype,"Visibility prototype must be optional");
    require(azurerender::parseCommandLine({"--visibility-prototype"}).options.visibilityPrototype,
            "Visibility prototype switch was not parsed");
    require(!defaults.options.qaDisableFaceCulling && !defaults.options.qaDisableDepthTest,
        "Face culling and depth must be enabled by default");
    require(azurerender::parseCommandLine({"--disable-multi-draw-indirect"}).options.multiDrawIndirectDisabled,
            "Single indirect command fallback was not parsed");
    require(azurerender::parseCommandLine({"--fixed-frame-step"}).options.fixedFrameStep,
            "Fixed simulation step was not parsed");
    require(!defaults.options.parallelRecordingDisabled,
            "Parallel recording should be enabled by default");
    require(!defaults.options.gpuCullingDisabled, "GPU culling should default to enabled");
    require(azurerender::parseCommandLine({"--disable-gpu-culling"}).options.gpuCullingDisabled,
            "GPU culling fallback option was not parsed");
    const auto serialRecording = azurerender::parseCommandLine({"--disable-parallel-recording"});
    require(serialRecording.options.parallelRecordingDisabled,
            "Single-thread recording option was not parsed");
    require(defaults.options.width == 1280, "Unexpected default width");
    require(defaults.options.height == 720, "Unexpected default height");
    require(defaults.options.captureFps == 60, "Unexpected default capture FPS");
    const auto help = azurerender::parseCommandLine({"--help"});
    require(help.showHelp, "--help was not parsed");
    require(
        std::string(azurerender::commandLineHelp()).find("Scenes:")
            != std::string::npos,
        "Detailed help is missing scene options");
}

void checkCaptureAndCulling() {
    const auto sequence = azurerender::parseCommandLine(
        {"--technical-sequence", "--capture-frames", "5", "--capture-dir", "frames"});
    require(sequence.options.technicalSequence, "One frame per chapter must be accepted");
    for (auto frames : {"4", "6"}) {
        expectError(CommandLineErrorCode::InvalidCombination, "--technical-sequence",
                    {"--technical-sequence", "--capture-frames", frames, "--capture-dir", "frames"});
    }
    const auto valid = azurerender::parseCommandLine({
        "--asset", "demo.gltf",
        "--create-scene", "demo.azscene",
        "--width", "1920",
        "--height", "1080",
        "--capture-dir", "capture",
        "--capture-frames", "10",
        "--capture-fps", "30",
        "--diagnostic-view", "normal",
        "--scene-type", "blackhole",
        "--hud"});
    require(
        valid.options.assetPath == "demo.gltf",
        "Asset path was not parsed");
    require(
        valid.createScenePath == "demo.azscene",
        "Scene path was not parsed");
    require(valid.options.width == 1920, "Width was not parsed");
    require(valid.options.height == 1080, "Height was not parsed");
    require(
        valid.options.captureFrameLimit == 10,
        "Frame count was not parsed");
    require(valid.options.captureFps == 30, "Capture FPS was not parsed");
    require(
        valid.options.renderSettings.diagnosticView == 1,
        "Diagnostic view was not parsed");
    require(
        valid.options.renderSettings.sceneType
            == azurerender::SceneType::Blackhole,
        "Scene type was not parsed");
    require(valid.options.hudEnabled, "HUD flag was not parsed");
    require(valid.options.gpuTimingEnabled, "GPU timing was not implied by HUD");
    const auto morphWeights = azurerender::parseCommandLine({
        "--qa-morph-weights", "0.75", "-0.25"});
    require(
        morphWeights.options.renderSettings.morphWeights[0] == 0.75F
            && morphWeights.options.renderSettings.morphWeights[1] == -0.25F,
        "Morph target weights were not parsed");

    const auto bindlessDefault = azurerender::parseCommandLine(
        {"--smoke-frames", "1"});
    require(
        !bindlessDefault.options.bindlessDisabled,
        "Bindless descriptors default to enabled");
    const auto legacyDescriptors = azurerender::parseCommandLine(
        {"--disable-bindless", "--smoke-frames", "1"});
    require(
        legacyDescriptors.options.bindlessDisabled,
        "--disable-bindless was not parsed");

    require(
        !valid.options.cullingDisabled,
        "Frustum culling defaults to enabled");
    const auto noCulling = azurerender::parseCommandLine(
        {"--disable-culling", "--smoke-frames", "1"});
    require(
        noCulling.options.cullingDisabled,
        "--disable-culling was not parsed");
}

void checkSceneSelection() {
    const auto characterDefault = azurerender::parseCommandLine({});
    require(
        characterDefault.options.renderSettings.sceneType
            == azurerender::SceneType::Character,
        "Default scene type must be Character");
    const auto sample = azurerender::parseCommandLine(
        {"--scene-type", "sample", "--smoke-frames", "1"});
    require(
        sample.options.renderSettings.sceneType == azurerender::SceneType::Sample,
        "Sample renderer must be selectable through the public CLI");
    const auto blackholeProfile = azurerender::parseCommandLine({
        "--scene-type", "blackhole",
        "--blackhole-quality", "balanced",
        "--blackhole-camera", "high"});
    require(
        azurerender::blackholeSettings(blackholeProfile.options.renderSettings.sceneSettings).quality
            == azurerender::BlackholeQuality::Balanced,
        "Blackhole quality profile was not parsed");
    require(
        azurerender::blackholeSettings(blackholeProfile.options.renderSettings.sceneSettings).camera
            == azurerender::BlackholeCamera::High,
        "Blackhole camera preset was not parsed");
    const auto overShoulder = azurerender::parseCommandLine({
        "--scene-type", "blackhole",
        "--blackhole-camera", "over-shoulder"});
    require(
        azurerender::blackholeSettings(overShoulder.options.renderSettings.sceneSettings).camera
            == azurerender::BlackholeCamera::OverShoulder,
        "Over-shoulder blackhole camera was not parsed");
    expectError(CommandLineErrorCode::InvalidValue, "--blackhole-quality",
        {"--blackhole-quality", "ultra"});
    require(azurerender::parseCommandLine({"--qa-animation"}).options.qaAnimation,
            "Fixed-camera animation playback must be accepted");
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--scene-type",
        {"--scene-type", "galaxy"});
}

void checkInvalidArguments() {
    expectError(
        CommandLineErrorCode::UnknownOption,
        "--unknown",
        {"--unknown"});
    expectError(
        CommandLineErrorCode::MissingValue,
        "--asset",
        {"--asset"});
    expectError(
        CommandLineErrorCode::MissingValue,
        "--asset",
        {"--asset", "--version"});
    expectError(
        CommandLineErrorCode::MissingValue,
        "--asset",
        {"--asset", ""});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--width",
        {"--width", "1280px"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--width",
        {"--width", "4294967296"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--qa-morph-weights",
        {"--qa-morph-weights", "nan", "0"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--smoke-frames",
        {"--smoke-frames", "18446744073709551616"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--smoke-frames",
        {"--smoke-frames", "-1"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--smoke-frames",
        {"--smoke-frames", "0"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--capture-fps",
        {"--capture-fps", "241"});
    expectError(
        CommandLineErrorCode::InvalidCombination,
        "--capture-dir/--capture-frames",
        {"--capture-dir", "capture"});
    expectError(
        CommandLineErrorCode::InvalidCombination,
        "--create-scene",
        {"--create-scene", "demo.azscene"});
    expectError(
        CommandLineErrorCode::InvalidCombination,
        "--scene/--create-scene/--editor",
        {"--scene", "a.azscene", "--editor", "b.azscene"});
    expectError(
        CommandLineErrorCode::InvalidCombination,
        "--qa-effect-state",
        {"--qa-effect-state", "enabled"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--qa-camera",
        {"--qa-camera", "sideways"});
    expectError(
        CommandLineErrorCode::InvalidValue,
        "--qa-isolation",
        {"--qa-isolation", "unknown"});

    require(
        std::string(azurerender::commandLineUsage()).find("Usage:") == 0,
        "Usage contract is missing");
}

}  // namespace

int main() try {
    checkRenderGraphReport();
    checkQaProfile();
    checkSceneExtensions();
    checkTimingAndExposure();
    checkProjectOptions();
    checkCameraDiagnostics();
    checkRendererDefaults();
    checkCaptureAndCulling();
    checkSceneSelection();
    checkInvalidArguments();
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
