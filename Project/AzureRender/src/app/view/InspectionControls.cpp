#include "app/view/InspectionControls.hpp"

#include "app/AzureRenderOptions.hpp"
#include "app/HudGeometry.hpp"
#include "app/QaProfile.hpp"
#include "app/view/InspectionPresets.hpp"

#include <sstream>

namespace azurerender {
InspectionControls::Change InspectionControls::portfolio(RenderSettings& settings) {
    constexpr std::uint32_t look = 1;
    applyShowcasePresetLook(settings, look);
    camera.orbit(settings.sceneType == SceneType::Character);
    return {Request::Restart, "View preset: 6 (portfolio orbit, " + std::string(showcasePresetName(look)) + ")"};
}

InspectionControls::Change InspectionControls::start(const AzureRenderOptions& options, RenderSettings& settings) {
    if (!options.projectFile.empty()) camera.rotating = false;
    frame_ = {};
    fps_ = options.captureFps;
    sequence_.reset();
    if (options.technicalSequence) sequence_.emplace(options.captureFrameLimit, fps_);
    if (options.portfolioMode) return portfolio(settings);
    return {};
}

InspectionControls::Framing InspectionControls::attach(const AzureRenderOptions& options,
        const QaProfile& qa, bool editorUi, RenderSettings& settings) {
    hud = options.hudEnabled || (!editorUi && options.editorMode);
    qa.applyLook(settings, options.renderSettings);
    if (!qa.enabled) return {};
    camera.frame(qa.camera, options.portfolioMode);
    return {qa.camera.framing == QaFraming::Subject,
            qa.camera.framing != QaFraming::Sweep && !options.qaAnimation};
}

DisplayPipelines::Bloom InspectionControls::bloom(const QaProfile& qa, bool previewOnly) noexcept {
    using Bloom = DisplayPipelines::Bloom;
    if (qa.effect.name == "bloom") {
        if (qa.state == "isolation") return Bloom::Isolated;
        if (!qa.effectEnabled()) return Bloom::Disabled;
    }
    return previewOnly ? Bloom::Isolated : Bloom::Scene;
}

std::string InspectionControls::describe(const RenderSettings& settings) const {
    std::ostringstream out;
    out << "Diagnostic view: " << kDisplayDiagnostics.at(settings.diagnosticView).name
        << ", stylized lighting: " << (settings.stylizedLightingEnabled ? "on" : "off")
        << ", internal outline: " << (settings.innerOutlineEnabled ? "on" : "off")
        << ", HUD: " << (hud ? "on" : "off");
    return out.str();
}

std::string InspectionControls::advanceCapture(std::uint64_t frame, RenderSettings& settings) {
    if (!sequence_) return {};
    const auto previous = frame_.index;
    frame_ = sequence_->at(frame);
    const auto& chapter = frame_.chapter();
    settings.diagnosticView = chapter.view;
    hud = chapter.hud;
    settings.stylizedLightingEnabled = true;
    settings.innerOutlineEnabled = true;
    if (previous == frame_.index) return {};
    return "Technical chapter " + std::to_string(frame_.index + 1) + "/" +
        std::to_string(kTechnicalChapters.size()) + ": " + chapter.name + " at frame " +
        std::to_string(frame) + " (" + std::to_string(static_cast<double>(frame) / fps_) + " s)";
}

HudContent InspectionControls::overlay() const {
    HudContent content;
    if (!sequence_) return content;
    content.fade = frame_.fade;
    if (frame_.showTitle) {
        content.title = frame_.chapter().title;
        content.subtitle = frame_.chapter().subtitle;
        content.titleOpacity = frame_.titleOpacity;
    }
    return content;
}
} // namespace azurerender
