#include "editor/EditorSession.hpp"
#include "editor/workbench/RenderTelemetry.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
Json edit(EditorSession& editor, const char* command, Json fields = Json::object(), std::string key = {}) {
    const auto result = editor.edit(command, fields, std::move(key));
    if (!result) throw std::runtime_error(std::string(command) + ": " + result.diagnostics.dump());
    return result.value;
}

struct Probe : ITransientResourceProbe {
    std::optional<std::string> diagnostic(const FrameRenderTelemetry& frame, unsigned resource) const override {
        if (frame.graph.resources.at(resource).transient) return "Copied target";
        return {};
    }
};

FrameRenderTelemetry makeFrame(unsigned submission, std::string condition = "A") {
    FrameRenderTelemetry result;
    result.submission = submission;
    result.width = 960;
    result.height = 540;
    result.pipeline = "inspection";
    result.path = "Separate";
    result.condition = std::move(condition);
    auto& graph = result.graph;
    graph.passes.resize(3);
    graph.passes[0].name = graph.passes[2].name = "Draw";
    graph.passes[1].name = "Culled";
    graph.passes[0].position = 1;
    graph.passes[2].position = 0;
    graph.executionOrder = {2, 0};
    graph.resources.push_back({"Output", RenderGraphSnapshot::Kind::Image, false, true, 0, 1});
    graph.resources.push_back({"Intermediate", RenderGraphSnapshot::Kind::Image, true, false, 0, 0, 0});
    graph.resources.push_back({"Geometry", RenderGraphSnapshot::Kind::Buffer, false, false, 0, 0});
    result.frameMs = static_cast<float>(submission);
    result.localMs = submission * .75F;
    result.recordMs = submission * .125F;
    result.localRecording = true;
    result.setPassTimes({result.frameMs, result.frameMs * .25F});
    return result;
}

void checkMissingSamples() {
    RenderTelemetry service;
    const auto empty = service.describe();
    check(empty["historyFrames"] == 0 && empty["gpuFrame"] == Json::array() &&
          empty["missing"]["gpuFrame"] == Json::array(), "An empty timeline has no missing frames");
    auto zero = makeFrame(1);
    zero.frameMs = zero.localMs = zero.recordMs = 0;
    zero.setPassTimes({0, 0});
    service.publish(std::move(zero));
    const auto publishGap = [&](unsigned submission) {
        auto frame = makeFrame(submission);
        frame.frameMs = std::numeric_limits<float>::quiet_NaN();
        frame.localMs = std::numeric_limits<float>::infinity();
        frame.recordMs = -2;
        frame.setPassTimes({});
        service.publish(std::move(frame));
    };
    publishGap(2);
    check(service.latest()->frameMs == -1 && service.latest()->localMs == -1 && service.latest()->recordMs == -1 &&
          service.statistics(0).samples == 1 && service.statistics(0).median == 0 &&
          service.statistics(0).current == -1, "Zero is a measurement, invalid values leave a gap");
    service.publish(makeFrame(3));
    const auto partial = service.currentPin();
    check(partial.gpuFrame.samples == 2 && partial.gpuFrame.mean == 1.5F && partial.gpuFrame.median == 1.5F &&
          partial.gpuFrame.p95 == 3 && partial.gpuFrame.current == 3 && service.statistics(2).median == 1.5F &&
          service.gpuFrame() == std::vector<float>{0, -1, 3}, "Gaps occupy plot slots but carry no statistical weight");
    const auto report = service.describe();
    check(report["historyFrames"] == 3 && report["gpuFrame"] == Json::array({0, 3}) &&
          report["gpuLocal"] == Json::array({0, 2.25}) && report["cpuRecord"] == Json::array({0, .375}) &&
          report["missing"]["gpuFrame"] == Json::array({1}) && report["missing"]["gpuLocal"] == Json::array({1}) &&
          report["missing"]["cpuRecord"] == Json::array({1}), "Export valid durations with aligned gap indices");
    for (unsigned i = 4; i < 3 + RenderTelemetry::historyLimit; ++i) publishGap(i);
    check(service.currentPin().gpuFrame.samples == 1 && service.statistics(2).median == 3,
          "The oldest measured frame is still inside the window");
    publishGap(3 + RenderTelemetry::historyLimit);
    const auto expired = service.currentPin();
    for (auto stats : {expired.gpuFrame, expired.gpuLocal, expired.cpuRecord, service.statistics(0), service.statistics(2)})
        check(stats.samples == 0 && stats.current == -1 && stats.mean == -1 && stats.median == -1 && stats.p95 == -1,
              "Continuous gaps must expire old measurements");
    const auto gaps = service.describe();
    check(gaps["historyFrames"] == RenderTelemetry::historyLimit && gaps["gpuFrame"] == Json::array() &&
          gaps["gpuLocal"] == Json::array() && gaps["cpuRecord"] == Json::array() &&
          gaps["missing"]["cpuRecord"].size() == RenderTelemetry::historyLimit,
          "A full window without queries exports empty duration arrays");
    service.publish(makeFrame(4 + RenderTelemetry::historyLimit));
    check(service.currentPin().gpuFrame.samples == 1 && service.statistics(2).samples == 1 &&
          service.statistics(1).samples == 0, "Timing resumes independently of culled passes");
}
} // namespace

int main() {
    try {
        checkMissingSamples();
        auto context = std::make_shared<EditorContext>(SceneDocument::fromAsset("basic.gltf"), "basic.azscene");
        EditorSession editor(context);
        auto& service = editor.renderTelemetry();
        const auto original = context->documentContent();
        check(!editor.edit("graph.pin") && !editor.edit("graph.view", {{"frozen", true}}),
              "An empty session cannot freeze or pin");
        service.registerDiagnostic("Output", "Luminance");
        editor.setViewportDiagnosticModes({"Beauty", "Luminance", "Copied target"});
        for (unsigned i = 1; i <= 200; ++i) service.publish(makeFrame(i));
        const auto pin = service.currentPin();
        check(service.gpuFrame().size() == 180 && service.gpuLocal().size() == 180 && service.cpuRecord().size() == 180 &&
              service.gpuFrame().front() == 21.F && pin.gpuFrame.samples == 180 && pin.gpuFrame.p95 == 191.F &&
              pin.gpuFrame.mean == 110.5F && pin.gpuFrame.median == 110.5F && pin.gpuFrame.current == 200.F,
              "Rolling median, average and nearest-rank P95");
        check(pin.passes.size() == 2 && pin.passes.front().first == pin.passes.back().first &&
              service.statistics(2).median == 110.5F && service.statistics(0).median == 27.625F &&
              service.statistics(1).samples == 0, "Map execution order to declaration IDs despite duplicate names");
        const auto current = edit(editor, "graph.describe");
        check(current["graph"]["schemaVersion"] == 2 && current["graph"]["executionOrder"] == Json::array({2, 0}) &&
              current["passMs"] == Json::array({50, -1, 200}), "Live report must preserve graph v2 and missing slots");
        edit(editor, "graph.view", {{"frozen", true}, {"hud", false}, {"telemetry", true}});
        edit(editor, "graph.pin");
        service.publish(makeFrame(201, "B"));
        check(service.latest()->submission == 200 && !service.state().hud && service.pins().size() == 1,
              "Freeze stopped both graph and histories");
        edit(editor, "history.undo");
        check(service.pins().empty() && service.state().frozen, "Undo a pinned snapshot");
        edit(editor, "history.redo");
        edit(editor, "graph.view", {{"frozen", false}, {"buffers", false}, {"groups", false}, {"clean", true}});
        service.publish(makeFrame(202, "B"));
        service.publish(makeFrame(201, "A"));
        check(service.gpuFrame().size() == 1 && service.statistics(0).samples == 1 &&
              service.latest()->submission == 202 && service.pins().front().gpuFrame.median == 110.5F &&
              !service.state().groups && !service.state().buffers && service.state().clean,
              "Changing conditions isolates histories and preserves baseline");
        for (unsigned i = 1; i < 4; ++i) edit(editor, "graph.pin");
        check(!editor.edit("graph.pin") && !editor.edit("graph.unpin", {{"index", 4}}), "Enforce four pins");
        edit(editor, "graph.unpin", {{"index", 0}});
        check(service.pins().front().condition == "B", "Promote next baseline on removal");
        edit(editor, "history.undo");
        check(service.pins().front().condition == "A", "Restore removed baseline");
        auto unavailable = makeFrame(203, "B");
        unavailable.localMs = -1;
        unavailable.setPassTimes({std::numeric_limits<float>::quiet_NaN()});
        service.publish(std::move(unavailable));
        check(service.statistics(2).current == -1 && service.statistics(2).samples == 1 &&
              service.gpuLocal().size() == 2 && service.gpuLocal().back() == -1, "Preserve a local timing gap");
        const auto gap = edit(editor, "graph.describe");
        check(gap["historyFrames"] == 2 && gap["gpuLocal"] == Json::array({151.5}) &&
              gap["missing"]["gpuLocal"] == Json::array({1}) && gap["missing"]["gpuFrame"] == Json::array() &&
              gap["cpuRecord"].size() == 2, "An unavailable local query does not shift the other histories");
        auto wholeFrame = makeFrame(204, "B");
        wholeFrame.localRecording = false;
        service.publish(std::move(wholeFrame));
        const auto scopes = edit(editor, "graph.describe");
        check(service.pins().front().localRecording && !service.currentPin().localRecording &&
              scopes["historyFrames"] == 1 && scopes["recordScope"] == "frame" &&
              scopes["live"]["recordScope"] == "frame" && scopes["pins"][0]["recordScope"] == "local" &&
              scopes["live"]["cpuRecord"]["median"] == 25.5 && scopes["pins"][0]["cpuRecord"]["samples"] == 180,
              "A change in recording scope resets live timing and preserves each pinned scope");
        check(service.canPreview(0) && !service.canPreview(1) && !service.canPreview(2), "Use only registered images");
        const auto beforeDiagnostic = context->documentVersion();
        check(edit(editor, "graph.preview", {{"resource", 0}}) == 1 && editor.viewportDiagnosticMode() == 1,
              "Preview is resolved through this renderer's catalog");
        edit(editor, "history.undo");
        check(!editor.viewportDiagnosticMode(), "Undo preview diagnostic");
        edit(editor, "history.redo");
        edit(editor, "viewport.diagnostic-cycle");
        check(editor.viewportDiagnosticMode() == 2, "Shared diagnostic cycling");
        edit(editor, "history.undo");
        check(editor.viewportDiagnosticMode() == 1 && context->documentVersion() == beforeDiagnostic,
              "Window diagnostics support undo and redo without invalidating document requests");
        service.setProbe(std::make_shared<Probe>());
        check(service.diagnostic(1) == 2 && !service.canPreview(2), "A probe extends the catalog for an intermediate image");
        editor.setViewportDiagnosticModes({"Beauty"});
        check(!service.canPreview(0) && !service.canPreview(1) && !editor.edit("graph.preview", {{"resource", 1}}),
              "A renderer change must unbind unavailable diagnostics");
        edit(editor, "graph.view", {{"canvas", {{"panX", 12}, {"zoom", 1.25}, {"selectedNode", 0}}}}, "pan");
        edit(editor, "graph.view", {{"canvas", {{"panX", 25}}}}, "pan");
        edit(editor, "history.cancel-edit");
        check(service.state().canvas.panX == 0 && service.state().canvas.selectedNode == ui::noGraphId, "Cancel pan");
        for (const auto& invalid : std::vector<Json>{{{"zoom", 0}}, {{"panY", 1.e8}}, {{"selectedNode", 1}},
                  {{"selectedEdge", 0}}, {{"selectedResource", 3}}, {{"search", std::string(181, 'x')}},
                  {{"focus", 7}}, {{"unknown", true}}})
            check(!editor.edit("graph.view", {{"canvas", invalid}}), "Reject invalid graph view fields");
        auto linked = makeFrame(205);
        linked.graph.edges.push_back({2, 0, RenderGraphSnapshot::Dependency::ReadAfterWrite, 0});
        service.publish(linked);
        edit(editor, "graph.view", {{"canvas", {{"selectedNode", 0}, {"selectedResource", 0}, {"selectedEdge", 0}}}});
        edit(editor, "graph.view", {{"groups", true}});
        linked.submission++;
        service.publish(linked);
        edit(editor, "history.undo");
        check(service.state().canvas.selectedEdge == 0, "Stable graph selections survive undo across frames");
        edit(editor, "history.redo");
        linked.submission++;
        linked.graph.passes[0].name = "Resolve";
        linked.graph.resources[0].kind = RenderGraphSnapshot::Kind::Buffer;
        service.publish(linked);
        edit(editor, "history.undo");
        const auto& selection = service.state().canvas;
        check(selection.selectedNode == ui::noGraphId && selection.selectedResource == ui::noGraphId &&
              selection.selectedEdge == ui::noGraphId && !service.state().groups,
              "Undo must not select unrelated passes, edges or resources that reused the same IDs");
        edit(editor, "history.redo");
        check(selection.selectedNode == ui::noGraphId && selection.selectedResource == ui::noGraphId &&
              selection.selectedEdge == ui::noGraphId && service.state().groups, "Redo also drops stale selections");
        check(!context->dirty() && !context->undoCount() && context->documentContent() == original,
              "Graph controls must leave source content untouched");
        std::cout << "Live graph sampling, comparison, diagnostics and history passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
