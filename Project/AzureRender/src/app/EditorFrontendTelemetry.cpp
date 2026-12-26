#include "app/EditorFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "editor/EditorSession.hpp"
#include "extensions/ISceneRenderer.hpp"
#include <sstream>

namespace azurerender {
namespace {
std::string activePath(const RenderGraphSnapshot& graph) {
    std::optional<PassGroupMode> mode;
    for (const auto& group : graph.groups) {
        if (group.members.empty() || !graph.passes.at(group.members.front()).position) continue;
        if (mode && *mode != group.mode) return "Mixed";
        mode = group.mode;
    }
    if (!mode) return "Default";
    switch (*mode) {
    case PassGroupMode::SubpassGroup: return "Subpasses";
    case PassGroupMode::DynamicLocalReadGroup: return "Local Read (DRLR)";
    default: return "Traditional";
    }
}

std::string conditionLabel(const FrameRenderTelemetry& f, const RenderSettings& s) {
    std::ostringstream label;
    label << f.path << "  /  " << f.pipeline << "  /  " << f.width << 'x' << f.height
          << "  /  AA " << s.antiAliasing << "  /  " << s.scalePercent << '%';
    if (s.pipeline) for (const auto& id : s.pipeline->featureIds) label << "  + " << id;
    label << "  /  EV " << s.grade.exposureEv << "  /  Outline " << (s.innerOutlineEnabled ? "on " : "off ")
          << s.outline.strength << "  /  Silhouette " << (s.silhouetteOutlineEnabled ? "on" : "off")
          << "  /  Shadow " << s.shadow.maximumFilterRadiusTexels << "  /  Light " << s.localLightStrength
          << "  /  Sky " << static_cast<unsigned>(s.sky.mode) << ' ' << s.sky.intensity << ' ' << s.sky.rotationDegrees
          << "  /  View " << s.diagnosticView << '.' << s.localLightView;
    if (s.sky.mode == SkyMode::Solid) for (float value : s.sky.color) label << ' ' << value;
    label << "  /  Bloom " << (s.bloom.enabled ? s.bloom.strength : 0.F)
          << ' ' << s.bloom.threshold << ' ' << s.bloom.softKnee << ' ' << s.bloom.scatter.value_or(-1.F)
          << "  /  Tone " << (!s.grade.toneMappingEnabled ? "off" :
                              (s.grade.toneCurve == ToneCurve::Neutral ? "neutral" : "aces"))
          << "  /  LUT " << s.grade.lutContribution << "  /  WB "
          << s.grade.whiteBalance[0] << ' ' << s.grade.whiteBalance[1];
    const auto& lens = s.lens;
    if (lens.active())
        label << "  /  Lens " << (lens.weatherFirst ? "wet first " : "defocus first ")
              << lens.rain << ' ' << lens.ripple << ' ' << lens.radius << ' ' << lens.focus << ' ' << lens.range;
    for (const auto& pass : f.graph.passes) {
        if (pass.name != "layered-2d-lighting") continue;
        label << "  /  2D " << s.layered.view << " L " << s.layered.light
              << " Weather " << s.layered.weather << " Defocus " << s.layered.blur;
        break;
    }
    return label.str();
}
} // namespace

void EditorFrontend::updateGraphCapture() {
    auto* session = app_.runOptions_.editorSession.get();
    const bool requested = session && session->workspace().visible("render-graph") &&
        !session->renderTelemetry().state().frozen;
    if (requested == app_.graphCapture_) return;
    app_.graphCapture_ = requested;
    pendingCaptures_.clear();
    if (requested) app_.createTimestampQueryPools();
}

void EditorFrontend::retireTimings(std::size_t slot, double frameMs, const std::vector<float>& times) {
    auto retired = pendingCaptures_.extract(slot);
    if (retired.empty()) return;
    auto& pending = retired.mapped();
    auto& session = *app_.runOptions_.editorSession;
    if (pending.document != session.context().documentId()) return;
    auto& frame = pending.frame;
    frame.frameMs = static_cast<float>(frameMs);
    frame.setPassTimes(times);
    if (pending.localSerial) {
        const auto& local = app_.localReadReport_.complete;
        if (local.serial == pending.localSerial) {
            frame.recordMs = static_cast<float>(local.cpuMs);
            if (local.hasTimestamp) frame.localMs = static_cast<float>(local.gpuMs);
        }
    }
    session.renderTelemetry().publish(std::move(frame));
}

void EditorFrontend::captureGraph(std::size_t slot, RenderGraphSnapshot&& graph, double cpuMs,
                                  std::uint64_t localSerial) {
    auto& session = *app_.runOptions_.editorSession;
    auto& pending = pendingCaptures_[slot];
    const auto& document = session.context().documentId();
    const auto& s = app_.effectiveRenderSettings_;
    FrameRenderTelemetry frame;
    frame.submission = app_.frameExecution_.nextSubmission();
    frame.graph = std::move(graph);
    frame.width = app_.sceneRenderExtent_.width;
    frame.height = app_.sceneRenderExtent_.height;
    frame.pipeline = s.pipeline ? s.pipeline->pipelineId : std::string(app_.sceneRenderer_->name());
    frame.path = activePath(frame.graph);
    frame.fovDegrees = (s.cameraView ? s.cameraView->fov : session.viewportView().fov) * 57.2957795F;
    frame.condition = conditionLabel(frame, s);
    frame.localRecording = localSerial != 0;
    if (!localSerial) frame.recordMs = static_cast<float>(cpuMs);
    pending = {std::move(frame), document, localSerial};
}
} // namespace azurerender
