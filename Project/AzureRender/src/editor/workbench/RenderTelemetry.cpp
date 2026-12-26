#include "editor/workbench/RenderTelemetry.hpp"
#include "render/RenderGraphJson.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace azurerender {
namespace {
using Json = nlohmann::json;

bool valid(float ms) { return std::isfinite(ms) && ms >= 0.F; }

float append(std::vector<float>& history, float ms) {
    if (history.empty()) history.reserve(RenderTelemetry::historyLimit);
    if (history.size() == RenderTelemetry::historyLimit) history.erase(history.begin());
    history.push_back(valid(ms) ? ms : -1.F);
    return history.back();
}

TimingStats summarize(const std::vector<float>& values) {
    TimingStats result;
    if (values.empty()) return result;
    std::array<float, RenderTelemetry::historyLimit> sorted;
    const auto end = std::copy_if(values.begin(), values.end(), sorted.begin(), valid);
    if (end == sorted.begin()) return result;
    result.samples = static_cast<std::size_t>(end - sorted.begin());
    result.current = values.back();
    result.mean = static_cast<float>(std::accumulate(sorted.begin(), end, 0.) / result.samples);
    std::sort(sorted.begin(), end);
    result.median = sorted[(result.samples - 1) / 2] * .5F + sorted[result.samples / 2] * .5F;
    result.p95 = sorted[(result.samples * 95 + 99) / 100 - 1];
    return result;
}

Json encode(const TimingStats& values) {
    return {{"current", values.current}, {"mean", values.mean}, {"median", values.median},
            {"p95", values.p95}, {"samples", values.samples}};
}

Json encode(const TelemetryPin& pin) {
    auto rows = Json::array();
    for (const auto& [name, stats] : pin.passes)
        rows.push_back({{"name", name}, {"stats", encode(stats)}});
    return {{"condition", pin.condition}, {"recordScope", pin.localRecording ? "local" : "frame"},
            {"gpuFrame", encode(pin.gpuFrame)}, {"gpuLocal", encode(pin.gpuLocal)},
            {"cpuRecord", encode(pin.cpuRecord)}, {"passes", std::move(rows)}};
}
} // namespace

void FrameRenderTelemetry::setPassTimes(const std::vector<float>& inExecutionOrder) {
    passMs.assign(graph.passes.size(), -1.F);
    for (std::size_t i = 0; i < std::min(graph.executionOrder.size(), inExecutionOrder.size()); ++i)
        if (valid(inExecutionOrder[i])) passMs.at(graph.executionOrder[i]) = inExecutionOrder[i];
}

void RenderTelemetry::publish(FrameRenderTelemetry frame) {
    if (view_.frozen || (latest_ && latest_->submission >= frame.submission)) return;
    if (!frame.submission || !frame.width || !frame.height || frame.condition.empty() ||
        frame.passMs.size() != frame.graph.passes.size())
        throw std::invalid_argument("Incomplete frame telemetry");
    const auto& graph = frame.graph;
    for (std::size_t i = 0; i < graph.executionOrder.size(); ++i)
        if (graph.passes.at(graph.executionOrder[i]).position != i)
            throw std::invalid_argument("Invalid telemetry execution order");
    const bool reset = !latest_ || latest_->condition != frame.condition || latest_->width != frame.width ||
        latest_->height != frame.height || latest_->pipeline != frame.pipeline || latest_->path != frame.path ||
        latest_->localRecording != frame.localRecording;
    if (reset) {
        gpuFrame_.clear();
        gpuLocal_.clear();
        cpuRecord_.clear();
        passHistory_.clear();
    }
    frame.frameMs = append(gpuFrame_, frame.frameMs);
    frame.localMs = append(gpuLocal_, frame.localMs);
    frame.recordMs = append(cpuRecord_, frame.recordMs);
    passHistory_.resize(graph.passes.size());
    for (std::size_t id = 0; id < graph.passes.size(); ++id) {
        auto& history = passHistory_[id];
        const auto& pass = graph.passes[id];
        if (!pass.position || (!reset && (id >= latest_->graph.passes.size() ||
            latest_->graph.passes[id].name != pass.name))) history.clear();
        // Never allocate a series for a pass outside the timestamp budget.
        // Once measured, even unavailable frames must age its previous samples.
        if (!pass.position || (history.empty() && !valid(frame.passMs[id]))) frame.passMs[id] = -1.F;
        else frame.passMs[id] = append(history, frame.passMs[id]);
    }

    auto& canvas = view_.canvas;
    const auto* previous = latest_ ? &latest_->graph : nullptr;
    const auto invalidPass = [&](unsigned id) {
        return id >= graph.passes.size() || !graph.passes[id].position || !previous ||
            id >= previous->passes.size() || graph.passes[id].name != previous->passes[id].name ||
            graph.passes[id].requestedQueue != previous->passes[id].requestedQueue ||
            graph.passes[id].graphics != previous->passes[id].graphics;
    };
    const auto invalidResource = [&](unsigned id) {
        return id >= graph.resources.size() || !graph.resources[id].firstUse || !previous ||
            id >= previous->resources.size() || graph.resources[id].name != previous->resources[id].name ||
            graph.resources[id].kind != previous->resources[id].kind;
    };
    if (canvas.selectedNode != ui::noGraphId && invalidPass(canvas.selectedNode)) canvas.selectedNode = ui::noGraphId;
    if (canvas.selectedResource != ui::noGraphId && invalidResource(canvas.selectedResource))
        canvas.selectedResource = ui::noGraphId;
    if (canvas.selectedEdge != ui::noGraphId) {
        const auto id = canvas.selectedEdge;
        if (!previous || id >= graph.edges.size() || id >= previous->edges.size()) canvas.selectedEdge = ui::noGraphId;
        else {
            const auto& edge = graph.edges[id];
            const auto& old = previous->edges[id];
            if (edge.from != old.from || edge.to != old.to || edge.resource != old.resource || edge.kind != old.kind ||
                invalidPass(edge.from) || invalidPass(edge.to) || (edge.resource && invalidResource(*edge.resource)))
                canvas.selectedEdge = ui::noGraphId;
        }
    }
    latest_ = std::move(frame);
}

TimingStats RenderTelemetry::statistics(unsigned pass) const {
    if (!latest_ || pass >= passHistory_.size()) return {};
    return summarize(passHistory_[pass]);
}

TelemetryPin RenderTelemetry::currentPin() const {
    if (!latest_) throw std::logic_error("Wait for a completed frame before pinning");
    TelemetryPin result;
    result.condition = latest_->condition;
    result.localRecording = latest_->localRecording;
    result.gpuFrame = summarize(gpuFrame_);
    result.gpuLocal = summarize(gpuLocal_);
    result.cpuRecord = summarize(cpuRecord_);
    for (const auto id : latest_->graph.executionOrder)
        result.passes.emplace_back(latest_->graph.passes[id].name, statistics(id));
    return result;
}

void RenderTelemetry::registerDiagnostic(std::string resource, std::string mode) {
    if (resource.empty() || mode.empty() || !diagnostics_.emplace(std::move(resource), std::move(mode)).second)
        throw std::invalid_argument("A diagnostic binding requires a unique resource and a mode");
}

void RenderTelemetry::setDiagnostics(const std::vector<std::string>& modes) {
    if (modes != modes_) modes_ = modes;
}

std::optional<unsigned> RenderTelemetry::diagnostic(unsigned resource) const {
    if (!latest_ || resource >= latest_->graph.resources.size()) return {};
    const auto& value = latest_->graph.resources[resource];
    if (value.kind != RenderGraphSnapshot::Kind::Image || !value.firstUse) return {};
    std::optional<std::string> mode;
    if (const auto found = diagnostics_.find(value.name); found != diagnostics_.end()) mode = found->second;
    else if (probe_) mode = probe_->diagnostic(*latest_, resource);
    if (!mode) return {};
    const auto matched = std::find(modes_.begin(), modes_.end(), *mode);
    if (matched == modes_.end()) return {};
    return static_cast<unsigned>(matched - modes_.begin());
}

nlohmann::json RenderTelemetry::describe() const {
    Json state = {{"canvas", encodeCanvas(view_.canvas)}, {"frozen", view_.frozen}, {"hud", view_.hud},
                  {"clean", view_.clean},
                  {"buffers", view_.buffers}, {"transients", view_.transients}, {"barriers", view_.barriers},
                  {"groups", view_.groups}, {"telemetry", view_.telemetry}};
    auto pins = Json::array();
    for (const auto& pin : pins_) pins.push_back(encode(pin));
    Json result = {{"state", std::move(state)}, {"pins", std::move(pins)}, {"submission", 0},
                   {"historyFrames", gpuFrame_.size()}, {"missing", Json::object()},
                   {"graph", nullptr}, {"passMs", Json::array()}};
    // Keep duration arrays numeric and compact. Missing indices refer to the
    // shared publication window, before filtering the samples.
    const auto writeHistory = [&](const char* name, const std::vector<float>& history) {
        auto& values = result[name] = Json::array();
        auto& missing = result["missing"][name] = Json::array();
        for (std::size_t i = 0; i < history.size(); ++i) {
            if (valid(history[i])) values.push_back(history[i]);
            else missing.push_back(i);
        }
    };
    writeHistory("gpuFrame", gpuFrame_);
    writeHistory("gpuLocal", gpuLocal_);
    writeHistory("cpuRecord", cpuRecord_);
    if (latest_) {
        const auto& f = *latest_;
        auto previews = Json::array();
        for (unsigned i = 0; i < f.graph.resources.size(); ++i)
            if (const auto mode = diagnostic(i)) previews.push_back({{"resource", i}, {"mode", *mode}});
        result.update({{"graph", describeRenderGraph(f.graph, f.submission)}, {"submission", f.submission},
                      {"width", f.width}, {"height", f.height}, {"pipeline", f.pipeline}, {"path", f.path},
                      {"condition", f.condition}, {"passMs", f.passMs}, {"previews", std::move(previews)},
                      {"fovDegrees", f.fovDegrees},
                      {"recordScope", f.localRecording ? "local" : "frame"}, {"live", encode(currentPin())}});
    }
    return result;
}
} // namespace azurerender
