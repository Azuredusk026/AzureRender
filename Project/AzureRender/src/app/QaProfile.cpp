#include "app/QaProfile.hpp"
#include "app/CommandLine.hpp"

#include <sstream>
#include <string>

namespace azurerender {
namespace {

constexpr float pi = 3.14159265358979323846F;
constexpr QaCameraPreset face(std::string_view name, float turn) {
    return {name, QaFraming::Fixed, pi * turn, kFaceView.position, kFaceView.target};
}

constexpr QaCameraPreset cameras[] = {
    {"scene", QaFraming::Scene},
    kSubjectView,
    kFaceView,
    face("face-three-quarter", 0.40F),
    face("face-three-quarter-left", 0.40F),
    face("face-three-quarter-right", 0.10F),
    face("face-side-left", 0.75F),
    face("face-side-right", -0.25F),
    {"back-detail", QaFraming::Fixed, pi * 1.25F,
     {1.45F, 1.58F, 1.72F}, {0.0F, 0.38F, 0.0F}},
    {"lighting-sweep", QaFraming::Sweep, 0, kSubjectView.position, kSubjectView.target},
};

constexpr QaLightPreset lights[] = {
    {"scene", 0}, {"stylized-key", 1}, {"neutral-material", 2}, {"specular-rim", 3}, {"rear-emissive", 4},
};

// Effect numbers are a shader contract. View numbers come from QaIsolation.hpp.
constexpr QaEffectPreset effects[] = {
    {"toon", 1, "diffuse-band"}, {"shadow", 2, "shadow-visibility"}, {"hair-kk", 3}, {"rim", 4},
    {"specular", 5}, {"emissive", 6}, {"outline", 7}, {"face-sdf", 8}, {"overlay", 9}, {"bloom", 10},
};

struct PathChoice {
    std::string_view name;
    RenderSettings::RenderPath path;
};
constexpr PathChoice paths[] = {
    {"traditional", RenderSettings::RenderPath::Traditional},
    {"subpasses", RenderSettings::RenderPath::Subpasses},
    {"dynamic", RenderSettings::RenderPath::DynamicRendering},
};

[[noreturn]] void unknown(const char* option, std::string_view value) {
    throw CommandLineError(CommandLineErrorCode::InvalidValue, option,
                           std::string("Unknown ") + option + ": " + std::string(value));
}

template<class Catalog>
const auto& preset(const Catalog& choices, const char* option,
                   std::string_view name, std::string_view fallback = {}) {
    if (name.empty()) name = fallback;
    for (const auto& choice : choices)
        if (choice.name == name) return choice;
    unknown(option, name);
}

std::string_view effectState(std::string_view value) {
    if (value.empty()) return "enabled";
    for (const auto* state : {"enabled", "disabled", "isolation"})
        if (state == value) return state;
    unknown("--qa-effect-state", value);
}

}  // namespace

bool hasQaOverrides(const AzureRenderOptions& options) noexcept {
    return !options.qaCamera.empty() || !options.qaLight.empty() || !options.qaEffect.empty()
        || !options.qaEffectState.empty() || !options.qaIsolation.empty();
}

QaProfile resolveQaProfile(const AzureRenderOptions& options) {
    if (!options.qaEffectState.empty() && options.qaEffect.empty())
        throw CommandLineError(CommandLineErrorCode::InvalidCombination, "--qa-effect-state",
                               "--qa-effect-state requires --qa-effect");

    QaProfile result;
    result.showcase = options.qaShowcasePresentation;
    result.exposureEv = options.qaExposureEv.value_or(0.F);
    result.enabled = hasQaOverrides(options) || options.qaLightScan || options.qaAnimation;
    if (result.enabled)
        result.camera = preset(cameras, "--qa-camera", options.qaCamera, "full-body-front");
    if (!options.renderPathName.empty())
        result.renderPath = preset(paths, "--render-path", options.renderPathName).path;
    if (!result.enabled) return result;

    result.light = preset(lights, "--qa-light", options.qaLight, "stylized-key");
    if (!options.qaEffect.empty()) result.effect = preset(effects, "--qa-effect", options.qaEffect);
    result.state = effectState(options.qaEffectState);

    // Validate an explicit view even if effect isolation will supersede it.
    if (!options.qaIsolation.empty()) {
        const auto* view = findQaIsolation(options.qaIsolation);
        if (!view) unknown("--qa-isolation", options.qaIsolation);
        result.view = *view;
    }
    if (result.state == "isolation") {
        const auto& effect = result.effect;
        const auto* view = findQaIsolation(effect.isolation.empty() ? effect.name : effect.isolation);
        if (!view) throw std::logic_error("QA effect has no isolation view");
        result.view = *view;
    }
    return result;
}

bool QaProfile::supportsShowcase(const RenderSettings& settings) noexcept {
    return settings.sceneType == SceneType::Character && settings.antiAliasing <= 2;
}

void QaProfile::validateOutput(const RenderSettings& settings, bool standalone) const {
    if (showcase && (!standalone || !supportsShowcase(settings)))
        throw std::invalid_argument("Showcase presentation requires standalone character capture with spatial anti-aliasing");
}

std::string QaProfile::describe() const {
    std::ostringstream out;
    out << "CQ-0 QA: camera=" << camera.name << ", light=" << light.name
        << ", effect=" << effect.name << ", state=" << state << ", isolation=" << isolationName();
    return out.str();
}

void QaProfile::applyLook(RenderSettings& settings, const RenderSettings& requested) const {
    if (renderPath) settings.renderPath = *renderPath;
    if (!enabled) return;

    if (light.look) {
        applyShowcasePresetLook(settings, light.look);
        settings.antiAliasing = requested.antiAliasing;
    }
    // Explicit disables take precedence over a complete lighting preset.
    if (!requested.stylizedLightingEnabled) settings.stylizedLightingEnabled = false;
    if (!requested.innerOutlineEnabled) settings.innerOutlineEnabled = false;
    settings.diagnosticView = view.postProcessView;
    if (view.shaderMode) {
        if (!showcase) settings.characterPresentation.backgroundEnabled = false;
        settings.innerOutlineEnabled = false;
        settings.silhouetteOutlineEnabled = false;
    }
    if (effect.name == "outline") {
        settings.innerOutlineEnabled = effectEnabled();
        settings.silhouetteOutlineEnabled = effectEnabled();
    }
}

void QaProfile::applyFrame(RenderSettings& settings) const {
    settings.characterPresentation.showcaseBackdrop = showcase;
    if (showcase || (!view.shaderMode && !view.preGradeComposite)) return;
    // Only touch the resolved frame. Pre-grade output keeps composite bloom.
    settings.grade = GradeSettings{};
    settings.grade.exposureEv = exposureEv;
    settings.grade.toneMappingEnabled = false;
    if (!view.preGradeComposite) settings.bloom.enabled = false;
}

}  // namespace azurerender
