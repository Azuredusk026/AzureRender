#include "CommandLine.hpp"
#include "QaIsolation.hpp"
#include "TechnicalSequence.hpp"

#include <charconv>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace azurerender {

namespace {

constexpr const char* kUsage =
    "Usage: AzureRender.exe [--help] [--asset <gltf/glb path>] [--version] "
    "[--check-resources] [--resource-root <directory>] "
    "[--environment <hdr/png/jpg path or cubemap directory>] "
    "[--scene <azscene path>] [--create-scene <azscene path>] "
    "[--editor <azscene path>] [--smoke-frames <positive integer>] "
    "[--portfolio] [--headless] [--width <pixels>] [--height <pixels>] "
    "[--anti-aliasing <off|edge|supersample|temporal|multisample>] "
    "[--gpu-timing] [--gpu-pass-timing] [--present-timing] [--gpu-timing-output <json path>] "
    "[--render-graph-output <new json path>] "
    "[--diagnostic-view <beauty|normal|outline|shadow>] "
    "[--no-stylized] [--no-inner-outline] [--hud] "
    "[--technical-sequence] "
    "[--qa-camera <preset>] [--qa-light <preset>] "
    "[--qa-camera-pose <px> <py> <pz> <tx> <ty> <tz> <fov-degrees>] "
    "[--qa-morph-weights <w0> <w1>] "
    "[--qa-effect <effect> --qa-effect-state <state>] "
    "[--qa-isolation <view>] [--qa-exposure <-8..8 EV>] [--qa-presentation showcase] [--render-path <traditional|subpasses|dynamic>] "
    "[--scene-type <renderer>] "
    "[--capture-dir <empty directory> "
    "--capture-frames <positive integer> --capture-fps <1-240>]";

constexpr const char* kHelp =
    "AzureRender 0.1 command-line reference\n\n"
    "Scenes:\n"
    "  --scene-type <renderer>\n"
    "                                      Select the renderer\n"
    "  --asset <gltf/glb>                  Character asset\n"
    "  --scene <azscene>                   Load a saved scene\n"
    "  --editor <azscene>                  Open the editor\n"
    "  --project <azureproject>            Open a project in the editor\n"
    "  --editor-project <azureproject>     Open a game project\n"
    "  --create-game <empty-directory>     Create a playable game template\n"
    "  --editor-close-policy <policy>     ask (default), save, discard\n"
    "  --editor-actions <json>             Run editor task commands\n"
    "  --validation-script <json>          Run versioned validation steps\n"
    "  --validation-report <json>          Write validation step results\n"
    "  --validation-token-env <name>       Enable control with an environment token\n"
    "  --validation-endpoint <json>        Write control address and assigned port\n"
    "  --validation-address <address>      IPv4 loopback address (127.0.0.1)\n"
    "  --validation-port <port>            Control port; 0 assigns a free port\n"
    "  --runtime-report <json>             Write gameplay evidence\n\n"
    "  --game-actions <json>               Replay fixed-route gameplay input\n"
    "Output:\n"
    "  --width <pixels> --height <pixels>  Output size\n"
    "  --anti-aliasing off|edge|supersample|temporal|multisample  Sampling quality\n"
    "  --capture-dir <empty-dir>           Deterministic PNG output\n"
    "  --capture-frames <N> --capture-fps <1-240>\n"
    "  --gpu-timing-output <json>          GPU frame timing\n"
    "  --render-graph-output <new.json>    Create a graph report for the first recorded view\n"
    "  --present-timing                   Observe Vulkan presentation timestamps in GPU report\n"
    "  --gpu-pass-timing                  Bounded render-graph pass timing\n\n"
    "Quality and QA:\n"
    "  --qa-camera <preset> --qa-light <preset>\n"
    "  --qa-camera scene --qa-light scene Preserve authored scene conditions\n"
    "  --qa-camera-pose <px> <py> <pz> <tx> <ty> <tz> <fov-degrees>\n"
    "                                      Override the runtime scene camera for capture\n"
    "  --qa-isolation <view>             Includes roughness, metallic, direct-specular, reflection, shaded-normal, object-shadow-visibility\n"
    "  --qa-isolation ao                 Material occlusion factor (white = unoccluded)\n"
    "  --qa-isolation indirect-irradiance  Diffuse incident light before material response and AO\n"
    "  --qa-isolation pre-grade          Composite RGB before grading, including authored bloom and fog\n"
    "  --qa-exposure <-8..8 EV>          Radiometric isolation exposure; default 0 EV\n"
    "  --qa-presentation showcase       Authored character display for QA capture\n"
    "  --qa-light-scan                    Rotate the key light through 120 frames\n"
    "  --qa-animation                     Play animation with a fixed QA camera\n"
    "  --qa-isolation brow-mask           Show visible eyebrow regions\n"
    "  Face cameras: face-front, face-three-quarter-left/right, face-side-left/right\n"
    "  --qa-morph-weights <w0> <w1>      Set Morph target weights\n"
    "  --diagnostic-view beauty|normal|outline|shadow\n"
    "  --hud --no-stylized --no-inner-outline\n"
    "  --disable-bindless                Force legacy per-material descriptors\n"
    "  --disable-culling                 Submit all instances without culling\n"
    "  --disable-compute-skinning        Use vertex-shader skinning and morph\n"
    "  --game-ui-scale <ratio>           Override the game UI pixel density (0.25 to 4)\n"
    "  --headless                        Render without a window in AzurePlayer\n"
    "  --disable-parallel-recording      Record every pass on the main thread\n"
    "  --disable-pipeline-inspection     Skip supported pipeline executable queries\n"
    "  --pipeline-statistics             Capture optional shader compile statistics\n"
    "  --disable-gpu-culling             Use CPU visibility and direct draws\n"
    "  --visibility-prototype            Emit stable GPU surface identities\n"
    "  --qa-disable-face-culling         Diagnose winding by rendering both faces\n"
    "  --qa-disable-surface-radiance    Use complete shading for paired diagnostics\n"
    "  --qa-disable-depth-test           Diagnose depth by showing submission order\n"
    "  --disable-multi-draw-indirect     Use one indirect command per call\n"
    "  --fixed-frame-step                Use deterministic 1/capture-fps simulation steps\n"
    "  --instances <N>                   Clone the asset entity N times (QA)\n\n"
    "Settings:\n"
    "  --set <name=JSON>                  Typed command-line override\n"
    "  --settings-file <json>             User settings layer\n"
    "  --default-settings <json>           Default file layer\n"
    "  --project-settings <json>           Project settings layer\n\n"
    "  --ai-python <executable>            Optional model tool interpreter\n"
    "  --ai-config <json>                  Tool-owned provider configuration\n"
    "  --ai-fixture <json>                 Fixed-response model service\n\n"
    "Utility:\n"
    "  --shader-reload <json>             Developer shader source configuration\n"
    "  --preview-views <json>             Independent offscreen view descriptors\n"
    "  --check-resources  Validate the installed resource tree\n"
    "  --smoke-frames <N> Exit after N rendered frames\n"
    "  --version          Print the version\n"
    "  --help             Print this reference\n";

[[noreturn]] void fail(
    const CommandLineErrorCode code,
    const std::string& option,
    const std::string& message) {
    throw CommandLineError(code, option, message);
}

const std::string& requireValue(
    const std::vector<std::string>& arguments,
    std::size_t& index,
    const std::string& option) {
    if (index + 1 >= arguments.size()
        || arguments[index + 1].empty()
        || arguments[index + 1].rfind("--", 0) == 0) {
        fail(
            CommandLineErrorCode::MissingValue,
            option,
            option + " requires a value");
    }
    return arguments[++index];
}

bool isOneOf(
    const std::string& value,
    const std::initializer_list<const char*> accepted) {
    for (const char* candidate : accepted) {
        if (value == candidate) return true;
    }
    return false;
}

std::uint64_t parseUnsigned(
    const std::string& value,
    const std::string& option) {
    std::uint64_t parsed = 0;
    const auto result = std::from_chars(
        value.data(), value.data() + value.size(), parsed);
    if (value.empty() || result.ec != std::errc{}
        || result.ptr != value.data() + value.size()) {
        fail(
            CommandLineErrorCode::InvalidValue,
            option,
            option + " requires an unsigned integer");
    }
    return parsed;
}

std::uint32_t parseUint32(
    const std::string& value,
    const std::string& option) {
    const std::uint64_t parsed = parseUnsigned(value, option);
    if (parsed > std::numeric_limits<std::uint32_t>::max()) {
        fail(
            CommandLineErrorCode::InvalidValue,
            option,
            option + " is outside the supported range");
    }
    return static_cast<std::uint32_t>(parsed);
}

float parseFiniteFloat(
    const std::string& value,
    const std::string& option) {
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof(value.c_str(), &end);
    if (value.empty() || errno == ERANGE
        || end != value.c_str() + value.size() || !std::isfinite(parsed)) {
        fail(
            CommandLineErrorCode::InvalidValue,
            option,
            option + " requires a finite number");
    }
    return parsed;
}

CameraViewDescriptor parseCameraPose(
    const std::vector<std::string>& arguments, std::size_t& index, const std::string& option) {
    CameraViewDescriptor pose;
    for (auto* point : {&pose.position, &pose.target}) {
        for (float& coordinate : *point) {
            coordinate = parseFiniteFloat(requireValue(arguments, index, option), option);
        }
    }
    const float fovDegrees = parseFiniteFloat(requireValue(arguments, index, option), option);
    const float dx = pose.target[0] - pose.position[0];
    const float dy = pose.target[1] - pose.position[1];
    const float dz = pose.target[2] - pose.position[2];
    const float horizontalLengthSquared = dx * dx + dz * dz;
    const float directionLengthSquared = horizontalLengthSquared + dy * dy;
    if (!std::isfinite(directionLengthSquared) || horizontalLengthSquared <= 1e-8F
        || horizontalLengthSquared <= 1e-8F * directionLengthSquared || fovDegrees < 1.F || fovDegrees > 179.F) {
        fail(CommandLineErrorCode::InvalidValue, option,
             "Camera pose requires a nonvertical direction and a vertical field of view from 1 to 179 degrees");
    }
    pose.fov = fovDegrees * (3.14159265358979323846F / 180.F);
    return pose;
}

void validateGraphOutput(const AzureRenderOptions& options) {
    if (options.renderGraphOutput.empty()) return;
    const auto resolve = [](const std::string& path) {
        namespace fs = std::filesystem;
        return fs::weakly_canonical(fs::absolute(fs::u8path(path)));
    };
    const auto graph = resolve(options.renderGraphOutput);
    for (const auto* output : {&options.gpuTimingOutput, &options.runtimeReportPath,
                               &options.validationReport, &options.validationEndpoint}) {
        if (output->empty()) continue;
#ifdef _WIN32
        const bool same = _wcsicmp(graph.c_str(), resolve(*output).c_str()) == 0;
#else
        const bool same = graph == resolve(*output);
#endif
        if (same)
            fail(CommandLineErrorCode::InvalidCombination, "--render-graph-output",
                 "Use a distinct path for the render graph report");
    }
}

void validate(const ParsedCommandLine& parsed) {
    validateGraphOutput(parsed.options);
    const auto& validation=parsed.options;
    if(validation.presentTimingEnabled && validation.gpuTimingOutput.empty())
        fail(CommandLineErrorCode::InvalidCombination,"--present-timing","Specify --gpu-timing-output for presentation timestamps");
    if(validation.validationAddress!="127.0.0.1")fail(CommandLineErrorCode::InvalidValue,"--validation-address","Control address requires IPv4 loopback");
    if(validation.validationTokenEnvironment.empty()!=validation.validationEndpoint.empty())
        fail(CommandLineErrorCode::InvalidCombination,"--validation-token-env","Control channel requires token environment and endpoint output");
    if(!validation.validationScript.empty()&&validation.validationReport.empty())
        fail(CommandLineErrorCode::InvalidCombination,"--validation-report","Script requires report output");
    const auto& options = parsed.options;
    if (options.qaCameraPose && (options.qaCamera != "scene" || options.editorMode))
        fail(CommandLineErrorCode::InvalidCombination, "--qa-camera-pose",
             "Camera pose requires --qa-camera scene in a runtime scene");
    if(!options.aiConfig.empty()&&!options.aiFixture.empty())fail(CommandLineErrorCode::InvalidCombination,"--ai-config/--ai-fixture","Choose provider configuration or fixed responses");
    if(!options.editorMode&&(!options.aiConfig.empty()||!options.aiFixture.empty()))fail(CommandLineErrorCode::InvalidCombination,"--ai-config","Model tooling requires an editor session");
    if(!options.editorActionsPath.empty() && !options.editorMode)fail(CommandLineErrorCode::InvalidCombination,"--editor-actions","--editor-actions requires an editor project");
    if(options.editorMode && !options.projectFile.empty() && (!parsed.scenePath.empty() || !parsed.editorScenePath.empty() || !parsed.createScenePath.empty()))fail(CommandLineErrorCode::InvalidCombination,"--editor-project","Editor project and scene entries are mutually exclusive");
    if (options.width < 64 || options.width > 7680
        || options.height < 64 || options.height > 4320) {
        fail(
            CommandLineErrorCode::InvalidValue,
            "--width/--height",
            "--width/--height must be within 64x64 and 7680x4320");
    }
    const bool hasCaptureDirectory = !options.captureDirectory.empty();
    const bool hasCaptureFrames = options.captureFrameLimit > 0;
    if (hasCaptureDirectory != hasCaptureFrames) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--capture-dir/--capture-frames",
            "--capture-dir and --capture-frames must be used together");
    }
    if (options.technicalSequence && options.captureFrameLimit < kTechnicalChapters.size()) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--technical-sequence",
            "--technical-sequence requires capture with at least 5 frames");
    }
    if (options.technicalSequence && options.captureFrameLimit % kTechnicalChapters.size() != 0) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--technical-sequence",
            "--technical-sequence capture frames must be divisible by 5");
    }
    if (!options.qaEffectState.empty() && options.qaEffect.empty()) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--qa-effect-state",
            "--qa-effect-state requires --qa-effect");
    }
    if (!options.qaCamera.empty()
        && !isOneOf(options.qaCamera, {
            "scene", "full-body-front", "face-front", "face-three-quarter",
            "face-three-quarter-left", "face-three-quarter-right",
            "face-side-left", "face-side-right", "back-detail", "lighting-sweep"})) {
        fail(CommandLineErrorCode::InvalidValue, "--qa-camera",
             "Unknown --qa-camera: " + options.qaCamera);
    }
    if (!options.renderPathName.empty()
        && !isOneOf(options.renderPathName, {
            "traditional", "subpasses", "dynamic"})) {
        fail(CommandLineErrorCode::InvalidValue, "--render-path",
             "Unknown --render-path: " + options.renderPathName);
    }
    if (!options.qaLight.empty()
        && !isOneOf(options.qaLight, {
            "scene", "neutral-material", "stylized-key", "specular-rim",
            "rear-emissive"})) {
        fail(CommandLineErrorCode::InvalidValue, "--qa-light",
             "Unknown --qa-light: " + options.qaLight);
    }
    if (!options.qaEffect.empty()
        && !isOneOf(options.qaEffect, {
            "toon", "shadow", "hair-kk", "rim", "specular", "emissive",
            "outline", "face-sdf", "overlay", "bloom"})) {
        fail(CommandLineErrorCode::InvalidValue, "--qa-effect",
             "Unknown --qa-effect: " + options.qaEffect);
    }
    if (!options.qaEffectState.empty()
        && !isOneOf(options.qaEffectState, {
            "enabled", "disabled", "isolation"})) {
        fail(CommandLineErrorCode::InvalidValue, "--qa-effect-state",
             "Unknown --qa-effect-state: " + options.qaEffectState);
    }
    const auto* isolation = findQaIsolation(options.qaIsolation);
    if (!options.qaIsolation.empty() && !isolation) {
        fail(CommandLineErrorCode::InvalidValue, "--qa-isolation",
             "Unknown --qa-isolation: " + options.qaIsolation);
    }
    if (options.qaShowcasePresentation
        && (options.qaIsolation.empty() || !hasCaptureFrames || options.qaExposureEv
            || options.editorMode || !options.projectFile.empty() || !parsed.editorScenePath.empty()
            || options.renderSettings.sceneType != SceneType::Character
            || options.renderSettings.antiAliasing > 2)) {
        fail(CommandLineErrorCode::InvalidCombination, "--qa-presentation",
             "Showcase presentation requires standalone character isolation capture and spatial anti-aliasing");
    }
    if(options.qaExposureEv){
        if(*options.qaExposureEv < -8.F || *options.qaExposureEv > 8.F)
            fail(CommandLineErrorCode::InvalidValue,"--qa-exposure","Diagnostic exposure requires -8 through 8 EV");
        if(!isolation || !isolation->supportsExposure
            || options.qaEffectState=="isolation")
            fail(CommandLineErrorCode::InvalidCombination,"--qa-exposure","Diagnostic exposure requires an explicit radiometric --qa-isolation");
    }
    const bool qaRequested = !options.qaCamera.empty()
        || !options.qaLight.empty()
        || !options.qaEffect.empty()
        || !options.qaEffectState.empty()
        || !options.qaIsolation.empty()
        || options.renderSettings.morphWeights[0] != 0.0F
        || options.renderSettings.morphWeights[1] != 0.0F;
    if (qaRequested && options.technicalSequence) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--qa-*",
            "CQ-0 --qa-* options cannot be combined with --technical-sequence");
    }
    const int sceneModes = static_cast<int>(!parsed.scenePath.empty())
        + static_cast<int>(!parsed.createScenePath.empty())
        + static_cast<int>(!parsed.editorScenePath.empty());
    if (sceneModes > 1) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--scene/--create-scene/--editor",
            "--scene, --create-scene, and --editor are mutually exclusive");
    }
    if (!parsed.createScenePath.empty() && options.assetPath.empty()) {
        fail(
            CommandLineErrorCode::InvalidCombination,
            "--create-scene",
            "--create-scene requires --asset");
    }
}

}  // namespace

CommandLineError::CommandLineError(
    const CommandLineErrorCode code,
    std::string option,
    std::string message)
    : std::invalid_argument(std::move(message)),
      code_(code),
      option_(std::move(option)) {}

const char* commandLineUsage() noexcept {
    static const auto usage = [] {
        std::string result(kUsage);
        for (const auto& option : builtinSceneSettings().options())
            result += " [" + option.flag + " <" + option.alternatives() + ">]";
        return result;
    }();
    return usage.c_str();
}

const char* commandLineHelp() noexcept {
    static const auto help = [] {
        std::string result(kHelp);
        result += "\nScene renderers:";
        for (unsigned i = 0; i < static_cast<unsigned>(SceneType::Count); ++i)
            result += std::string(" ") + sceneTypeName(static_cast<SceneType>(i));
        result += '\n';
        for (const auto& option : builtinSceneSettings().options())
            result += "  " + option.flag + " " + option.alternatives() + "\n";
        return result;
    }();
    return help.c_str();
}

ParsedCommandLine parseCommandLine(
    const std::vector<std::string>& arguments, AzureRenderOptions initialOptions) {
    return parseCommandLine(arguments, std::move(initialOptions), builtinSceneSettings());
}

ParsedCommandLine parseCommandLine(const std::vector<std::string>& arguments,
    AzureRenderOptions initialOptions, const SceneSettingsRegistry& registry) {
    ParsedCommandLine parsed;
    parsed.options = std::move(initialOptions);
    bool graphOutputSpecified = false;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::string& argument = arguments[index];
        const auto* sceneOption = registry.findFlag(argument);
        if (argument == "--help") {
            parsed.showHelp = true;
        } else if (argument == "--create-game") {
            parsed.createGamePath = requireValue(arguments,index,argument);
            if(arguments.size()!=2)fail(CommandLineErrorCode::InvalidCombination,argument,"--create-game is a standalone command");
        } else if (argument == "--editor-project" || argument == "--project") {
            parsed.options.projectFile = requireValue(arguments,index,argument);parsed.options.editorMode=true;
        } else if (argument == "--editor-close-policy") {
            const auto value=requireValue(arguments,index,argument);
            if(value!="ask"&&value!="save"&&value!="discard")fail(CommandLineErrorCode::InvalidValue,argument,"Expected ask, save or discard");
            parsed.options.editorClosePolicy=value;
        } else if (argument == "--editor-actions") {
            parsed.options.editorActionsPath = requireValue(arguments,index,argument);
        } else if (argument == "--set") {
            const auto expression=requireValue(arguments,index,argument);const auto separator=expression.find('=');
            if(separator==std::string::npos||separator==0)fail(CommandLineErrorCode::InvalidValue,argument,"Use name=JSON for a setting");
            try {
                const auto value=nlohmann::json::parse(expression.substr(separator+1));
                if(!(value.is_boolean()||value.is_string()||value.is_number()))throw std::invalid_argument("Setting must be scalar");
                parsed.options.settingOverrides[expression.substr(0,separator)]=value;
            }catch(const std::exception&){fail(CommandLineErrorCode::InvalidValue,argument,"Invalid setting JSON");}
        } else if (argument == "--settings-file") {
            parsed.options.settingsFile=requireValue(arguments,index,argument);
        } else if (argument == "--shader-reload") {
            parsed.options.shaderReloadConfig=requireValue(arguments,index,argument);
        } else if (argument == "--preview-views") {
            parsed.options.previewViews=requireValue(arguments,index,argument);
        } else if (argument == "--ai-python") {
            parsed.options.aiPython=requireValue(arguments,index,argument);
        } else if (argument == "--ai-config") {
            parsed.options.aiConfig=requireValue(arguments,index,argument);
        } else if (argument == "--ai-fixture") {
            parsed.options.aiFixture=requireValue(arguments,index,argument);
        } else if (argument == "--default-settings") {
            parsed.options.defaultSettingsFile=requireValue(arguments,index,argument);
        } else if (argument == "--project-settings") {
            parsed.options.projectSettingsFile=requireValue(arguments,index,argument);
        } else if (argument == "--validation-script") {
            parsed.options.validationScript=requireValue(arguments,index,argument);
        } else if (argument == "--validation-report") {
            parsed.options.validationReport=requireValue(arguments,index,argument);
        } else if (argument == "--validation-token-env") {
            parsed.options.validationTokenEnvironment=requireValue(arguments,index,argument);
        } else if (argument == "--validation-endpoint") {
            parsed.options.validationEndpoint=requireValue(arguments,index,argument);
        } else if (argument == "--validation-address") {
            parsed.options.validationAddress=requireValue(arguments,index,argument);
        } else if (argument == "--validation-port") {
            const auto port=parseUint32(requireValue(arguments,index,argument),argument);
            if(port>65535)fail(CommandLineErrorCode::InvalidValue,argument,"Port exceeds 65535");
            parsed.options.validationPort=static_cast<std::uint16_t>(port);
        } else if (argument == "--runtime-report") {
            parsed.options.runtimeReportPath = requireValue(arguments,index,argument);
        } else if (argument == "--smoke-frames") {
            parsed.options.smokeFrameLimit = parseUnsigned(
                requireValue(arguments, index, argument), argument);
            if (parsed.options.smokeFrameLimit == 0) {
                fail(CommandLineErrorCode::InvalidValue, argument,
                     "--smoke-frames must be greater than zero");
            }
        } else if (argument == "--version") {
            parsed.showVersion = true;
        } else if (argument == "--check-resources") {
            parsed.checkResources = true;
        } else if (argument == "--asset") {
            parsed.options.assetPath = requireValue(arguments, index, argument);
        } else if (argument == "--environment") {
            parsed.options.environmentPath =
                requireValue(arguments, index, argument);
        } else if (argument == "--resource-root") {
            parsed.options.resourceRoot =
                requireValue(arguments, index, argument);
        } else if (argument == "--scene") {
            parsed.scenePath = requireValue(arguments, index, argument);
        } else if (argument == "--create-scene") {
            parsed.createScenePath = requireValue(arguments, index, argument);
        } else if (argument == "--editor") {
            parsed.editorScenePath = requireValue(arguments, index, argument);
        } else if (argument == "--capture-dir") {
            parsed.options.captureDirectory =
                requireValue(arguments, index, argument);
        } else if (argument == "--capture-frames") {
            parsed.options.captureFrameLimit = parseUnsigned(
                requireValue(arguments, index, argument), argument);
            if (parsed.options.captureFrameLimit == 0) {
                fail(CommandLineErrorCode::InvalidValue, argument,
                     "--capture-frames must be greater than zero");
            }
        } else if (argument == "--capture-fps") {
            parsed.options.captureFps = parseUint32(
                requireValue(arguments, index, argument), argument);
            if (parsed.options.captureFps == 0
                || parsed.options.captureFps > 240) {
                fail(CommandLineErrorCode::InvalidValue, argument,
                     "--capture-fps must be between 1 and 240");
            }
        } else if (argument == "--width") {
            parsed.options.width = parseUint32(
                requireValue(arguments, index, argument), argument);
        } else if (argument == "--height") {
            parsed.options.height = parseUint32(
                requireValue(arguments, index, argument), argument);
        } else if (argument == "--portfolio") {
            parsed.options.portfolioMode = true;
        } else if (argument == "--present-timing") {
            parsed.options.presentTimingEnabled = true;
            parsed.options.gpuTimingEnabled = true;
        } else if (argument == "--gpu-pass-timing") {
            parsed.options.gpuPassTimingEnabled = true;
            parsed.options.gpuTimingEnabled = true;
        } else if (argument == "--gpu-timing") {
            parsed.options.gpuTimingEnabled = true;
        } else if (argument == "--disable-bindless") {
            parsed.options.bindlessDisabled = true;
        } else if (argument == "--disable-culling") {
            parsed.options.cullingDisabled = true;
        } else if (argument == "--qa-disable-face-culling") {
            parsed.options.qaDisableFaceCulling = true;
        } else if (argument == "--qa-disable-surface-radiance") {
            parsed.options.qaDisableSurfaceRadianceReuse = true;
        } else if (argument == "--qa-disable-depth-test") {
            parsed.options.qaDisableDepthTest = true;
        } else if (argument == "--disable-compute-skinning") {
            parsed.options.computeSkinningDisabled = true;
        } else if (argument == "--game-ui-scale") {
            const float scale = parseFiniteFloat(requireValue(arguments, index, argument), argument);
            if (scale < 0.25F || scale > 4.0F)
                fail(CommandLineErrorCode::InvalidValue, argument, "Game UI scale must be between 0.25 and 4");
            parsed.options.gameUiScale = scale;
        } else if (argument == "--headless") {
            parsed.options.headless = true;
        } else if (argument == "--disable-parallel-recording") {
            parsed.options.parallelRecordingDisabled = true;
        } else if (argument == "--disable-pipeline-inspection") {
            parsed.options.pipelineInspectionDisabled = true;
        } else if (argument == "--pipeline-statistics") {
            parsed.options.pipelineStatistics = true;
        } else if (argument == "--disable-gpu-culling") {
            parsed.options.gpuCullingDisabled = true;
        } else if (argument == "--visibility-prototype") {
            parsed.options.visibilityPrototype = true;
        } else if (argument == "--disable-multi-draw-indirect") {
            parsed.options.multiDrawIndirectDisabled = true;
        } else if (argument == "--fixed-frame-step") {
            parsed.options.fixedFrameStep = true;
        } else if (argument == "--instances") {
            parsed.options.instanceCount = parseUint32(
                requireValue(arguments, index, argument), argument);
            if (parsed.options.instanceCount == 0) {
                fail(
                    CommandLineErrorCode::InvalidValue,
                    argument,
                    "--instances must be greater than zero");
            }
        } else if (argument == "--render-graph-output") {
            if (graphOutputSpecified)
                fail(CommandLineErrorCode::InvalidCombination, argument, "Expected one graph output path");
            parsed.options.renderGraphOutput = requireValue(arguments, index, argument);
            graphOutputSpecified = true;
        } else if (argument == "--gpu-timing-output") {
            parsed.options.gpuTimingEnabled = true;
            parsed.options.gpuTimingOutput =
                requireValue(arguments, index, argument);
        } else if (argument == "--diagnostic-view") {
            const std::string& view = requireValue(arguments, index, argument);
            if (view == "beauty") {
                parsed.options.renderSettings.diagnosticView = 0;
            } else if (view == "normal") {
                parsed.options.renderSettings.diagnosticView = 1;
            } else if (view == "outline") {
                parsed.options.renderSettings.diagnosticView = 2;
            } else if (view == "shadow") {
                parsed.options.renderSettings.diagnosticView = 3;
            } else {
                fail(
                    CommandLineErrorCode::InvalidValue,
                    argument,
                    "--diagnostic-view must be beauty, normal, outline, or shadow");
            }
        } else if (argument == "--no-stylized") {
            parsed.options.renderSettings.stylizedLightingEnabled = false;
        } else if (argument == "--anti-aliasing") {
            const auto& value=requireValue(arguments,index,argument);
            if(value=="off")parsed.options.renderSettings.antiAliasing=0;
            else if(value=="edge")parsed.options.renderSettings.antiAliasing=1;
            else if(value=="supersample")parsed.options.renderSettings.antiAliasing=2;
            else if(value=="temporal")parsed.options.renderSettings.antiAliasing=3;
            else if(value=="multisample")parsed.options.renderSettings.antiAliasing=4;
            else fail(CommandLineErrorCode::InvalidValue,argument,"Expected off, edge, supersample, temporal, or multisample");
        } else if (argument == "--no-inner-outline") {
            parsed.options.renderSettings.innerOutlineEnabled = false;
        } else if (argument == "--hud") {
            parsed.options.hudEnabled = true;
            parsed.options.gpuTimingEnabled = true;
        } else if (argument == "--technical-sequence") {
            parsed.options.technicalSequence = true;
            parsed.options.portfolioMode = true;
            parsed.options.gpuTimingEnabled = true;
        } else if (argument == "--qa-morph-weights") {
            parsed.options.renderSettings.morphWeights[0] = parseFiniteFloat(
                requireValue(arguments, index, argument), argument);
            parsed.options.renderSettings.morphWeights[1] = parseFiniteFloat(
                requireValue(arguments, index, argument), argument);
        } else if (argument == "--qa-camera") {
            parsed.options.qaCamera = requireValue(arguments, index, argument);
        } else if (argument == "--qa-camera-pose") {
            parsed.options.qaCameraPose = parseCameraPose(arguments, index, argument);
        } else if (argument == "--qa-light") {
            parsed.options.qaLight = requireValue(arguments, index, argument);
        } else if (argument == "--qa-light-scan") {
            parsed.options.qaLightScan = true;
        } else if (argument == "--qa-animation") {
            parsed.options.qaAnimation = true;
        } else if (argument == "--game-actions") {
            parsed.options.gameActionsPath = requireValue(arguments,index,argument);
        } else if (argument == "--qa-effect") {
            parsed.options.qaEffect = requireValue(arguments, index, argument);
        } else if (argument == "--qa-effect-state") {
            parsed.options.qaEffectState =
                requireValue(arguments, index, argument);
        } else if (argument == "--render-path") {
            parsed.options.renderPathName =
                requireValue(arguments, index, argument);
        } else if (argument == "--scene-type") {
            const std::string& sceneTypeName =
                requireValue(arguments, index, argument);
            try {
                parsed.options.renderSettings.sceneType =
                    azurerender::sceneTypeFromString(sceneTypeName);
            } catch (const std::invalid_argument&) {
                fail(
                    CommandLineErrorCode::InvalidValue,
                    argument,
                    "Unknown scene type: " + sceneTypeName);
            }
        } else if (argument == "--qa-isolation") {
            parsed.options.qaIsolation = requireValue(arguments, index, argument);
        } else if (argument == "--qa-presentation") {
            if (requireValue(arguments, index, argument) != "showcase") {
                fail(CommandLineErrorCode::InvalidValue, argument, "Expected showcase QA presentation");
            }
            parsed.options.qaShowcasePresentation = true;
        } else if (argument == "--qa-exposure") {
            parsed.options.qaExposureEv=parseFiniteFloat(requireValue(arguments,index,argument),argument);
        } else if (sceneOption) {
            const auto& value = requireValue(arguments, index, argument);
            try {
                sceneOption->parse(parsed.options.renderSettings.sceneSettings, value);
            } catch (const std::invalid_argument& error) {
                fail(CommandLineErrorCode::InvalidValue, argument, error.what());
            }
            continue;
        } else {
            fail(
                CommandLineErrorCode::UnknownOption,
                argument,
                "Unknown option: " + argument + "\n" + commandLineUsage());
        }
        if (sceneOption) {
            fail(CommandLineErrorCode::InvalidCombination, argument,
                "Scene option conflicts with a host command: " + argument);
        }
    }
    validate(parsed);
    return parsed;
}

}  // namespace azurerender
