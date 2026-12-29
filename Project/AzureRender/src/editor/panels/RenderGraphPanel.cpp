#include "editor/ImGuiEditorLayer.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/workbench/RenderGraphView.hpp"
#include "editor/workbench/RenderTelemetry.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Containers.hpp"
#include "ui/TelemetryPlots.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace azurerender {
namespace {
using Graph = RenderGraphSnapshot;
using Id = Graph::Id;
using Canvas = ui::NodeGraphCanvasState;
using Focus = ui::GraphFocus;
using Tone = ui::GraphTone;
using Observe = std::function<void(const std::string&)>;

bool matches(const std::string& label, const std::string& query) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return query.empty() || std::search(label.begin(), label.end(), query.begin(), query.end(),
        [&](char a, char b) { return lower(a) == lower(b); }) != label.end();
}

void tooltip(const std::string& text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) || !ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// Leave a distinguishing suffix for families of passes with the same prefix.
std::string shortLabel(const std::string& text) {
    const float width = ImGui::GetContentRegionAvail().x;
    if (width <= 0 || ImGui::CalcTextSize(text.c_str()).x <= width) return text;
    const float room = width - ImGui::CalcTextSize("...").x;
    if (room <= 0) return "...";
    const auto split = text.find_last_of(" /-_.:");
    auto suffix = split == std::string::npos ? std::string{} : text.substr(split + 1);
    if (ImGui::CalcTextSize(suffix.c_str()).x > room * .6F) suffix.clear();
    const char* end = nullptr;
    ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), room - ImGui::CalcTextSize(suffix.c_str()).x,
                                    0, text.c_str(), nullptr, &end);
    return std::string(text.c_str(), end) + "..." + suffix;
}

void field(const char* name, const std::string& value) {
    const float indent = ImGui::GetCursorPosX() + std::min(ImGui::GetContentRegionAvail().x * .4F,
                                                         ImGui::GetFontSize() * 6.8F);
    ImGui::TextDisabled("%s", name);
    ImGui::SameLine(indent);
    ImGui::BeginGroup();
    ImGui::TextWrapped("%s", value.c_str());
    ImGui::EndGroup();
}

template<class T>
std::string optionalNumber(std::optional<T> number) {
    return number ? std::to_string(*number) : "--";
}

void clearSelection(Canvas& canvas) {
    canvas.selectedNode = canvas.selectedResource = canvas.selectedEdge = ui::noGraphId;
    canvas.search.clear();
    canvas.focus = Focus::None;
}

struct PostEdits {
    std::optional<std::string> view;
    nlohmann::json values = nlohmann::json::object();
    std::string mergeKey;
    bool endDrag = false;
};

// The inspector emits a selection into the same candidate state as the canvas.
// The panel commits it only after focus and navigation have been resolved.
struct Inspector {
    EditorSession& session;
    const Graph& graph;
    graphview::Filters filters;
    const Observe& observe;
    Canvas& canvas;
    PostEdits& post;
    std::optional<Id> preview;
    std::optional<unsigned> layeredView;
    int row = 0;

    bool link(const std::string& key, const std::string& label) {
        ui::ScopedId scope(++row);
        const bool clicked = ImGui::Selectable(shortLabel(label).c_str());
        if (ImGui::IsItemVisible()) observe(key);
        tooltip(label);
        if (clicked) {
            clearSelection(canvas);
            canvas.focus = Focus::Selected;
        }
        return clicked;
    }

    void passLink(Id id, const std::string& prefix = {}) {
        const auto& pass = graph.passes.at(id);
        const auto text = prefix + optionalNumber(pass.position) + "    " + pass.name;
        if (link("graph.pass." + std::to_string(id), text)) canvas.selectedNode = id;
    }

    void resourceLink(Id id) {
        const auto& resource = graph.resources.at(id);
        const auto text = std::string(graphview::resourceType(resource.kind)) + "    " + resource.name;
        if (link("graph.resource." + std::to_string(id), text)) canvas.selectedResource = id;
    }

    void edgeLink(Id id) {
        const auto& edge = graph.edges.at(id);
        const auto text = std::to_string(edge.from) + " -> " + std::to_string(edge.to) + "    " +
                          (edge.resource ? graph.resources.at(*edge.resource).name : "Explicit");
        if (link("graph.edge." + std::to_string(id), text)) canvas.selectedEdge = id;
    }

    void overview(const std::string& search) {
        const bool searching = !search.empty();
        ImGui::TextColored(ui::graphColor(Tone::Accent), "%s", searching ? "Search Results" : "Frame Overview");
        if (searching) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear")) clearSelection(canvas);
            observe("graph.clear");
        } else {
            ImGui::TextDisabled("%zu passes   /   %zu resources   /   %zu barriers",
                                graph.executionOrder.size(), graph.resources.size(), graph.barriers.size());
        }
        bool any = false;
        if (filters.groups) {
            for (const auto& group : graph.groups) {
                if (group.members.empty() || !graph.passes.at(group.members.front()).position) continue;
                const auto label = std::string(graphview::groupMode(group.mode)) + "    " + group.name;
                if (!matches(label, search)) continue;
                if (!any) ImGui::SeparatorText("Pass Groups");
                any = true;
                if (link("graph.group." + std::to_string(group.id), label)) canvas.selectedNode = group.members.front();
                if (!group.handoffs.empty())
                    ImGui::TextDisabled("%s", graphview::synchronization(group.handoffs.front().sync));
            }
        }
        bool first = true;
        for (auto id : graph.executionOrder) {
            if (!matches(graph.passes.at(id).name, search)) continue;
            if (first) ImGui::SeparatorText("Passes");
            first = false;
            any = true;
            passLink(id);
        }
        first = true;
        for (Id id = 0; id < graph.resources.size(); ++id) {
            const auto& resource = graph.resources[id];
            if (!resource.firstUse || !graphview::visible(resource, filters) || !matches(resource.name, search)) continue;
            if (first) ImGui::SeparatorText("Resources");
            first = false;
            any = true;
            resourceLink(id);
        }
        if (!any) ImGui::TextDisabled("No matches in this view");
    }

    void scopes(std::uint32_t srcStages, std::uint32_t dstStages, std::uint32_t srcAccess,
                std::uint32_t dstAccess) const {
        field("Src stage", graphview::stages(srcStages));
        field("Src access", graphview::access(srcAccess));
        field("Dst stage", graphview::stages(dstStages));
        field("Dst access", graphview::access(dstAccess));
    }

    void handoffs(std::optional<Id> pass, std::optional<Id> resource) const {
        for (const auto& group : graph.groups) {
            for (const auto& h : group.handoffs) {
                if (pass && h.from != *pass && h.to != *pass) continue;
                if (resource && std::none_of(h.inputs.begin(), h.inputs.end(),
                    [&](const auto& input) { return input.resource == *resource; })) continue;
                ImGui::SeparatorText(graphview::synchronization(h.sync));
                field("Members", std::to_string(h.from) + " -> " + std::to_string(h.to));
                for (const auto& input : h.inputs) {
                    if (resource && *resource != input.resource) continue;
                    ImGui::TextWrapped("%s", graph.resources.at(input.resource).name.c_str());
                    ImGui::TextDisabled("Location %u  /  Input %u", input.location, input.inputIndex);
                }
                if (filters.barriers) {
                    const auto& d = h.dependency;
                    field("By region", d.dependencyFlags & VK_DEPENDENCY_BY_REGION_BIT ? "Yes" : "No");
                    scopes(d.srcStageMask, d.dstStageMask, d.srcAccessMask, d.dstAccessMask);
                }
            }
        }
    }

    void barriers(std::optional<Id> pass, std::optional<Id> resource) const {
        if (!filters.barriers) return;
        ImGui::SeparatorText("Barriers");
        bool any = false;
        for (const auto& b : graph.barriers) {
            if ((pass && pass != b.pass) || (resource && *resource != b.resource)) continue;
            if (any) ImGui::Separator();
            any = true;
            const char* point = "";
            switch (b.point) {
            case Graph::Point::InitialRelease: point = "Initial release"; break;
            case Graph::Point::BeforePass: point = "Before pass"; break;
            case Graph::Point::AfterPass: point = "After pass"; break;
            case Graph::Point::FinalAcquire: point = "Final acquire"; break;
            case Graph::Point::RestoreImport: point = "Restore import"; break;
            }
            ImGui::TextColored(ui::graphColor(Tone::Accent), "%s  %s", point,
                               b.pass ? std::to_string(*b.pass).c_str() : "");
            if (pass) ImGui::TextWrapped("%s", graph.resources.at(b.resource).name.c_str());
            else if (b.pass) ImGui::TextWrapped("%s", graph.passes.at(*b.pass).name.c_str());
            scopes(b.srcStages, b.dstStages, b.srcAccess, b.dstAccess);
            if (b.oldLayout) field("Old layout", graphview::layoutName(*b.oldLayout));
            if (b.newLayout) field("New layout", graphview::layoutName(*b.newLayout));
            if (b.srcFamily != VK_QUEUE_FAMILY_IGNORED || b.dstFamily != VK_QUEUE_FAMILY_IGNORED) {
                const auto family = [](std::uint32_t id) {
                    return id == VK_QUEUE_FAMILY_IGNORED ? std::string("Ignored") : std::to_string(id);
                };
                field("Queue family", family(b.srcFamily) + " -> " + family(b.dstFamily));
            }
        }
        if (!any) ImGui::TextDisabled("None");
    }

    void effectSlider(const char* key, const char* label, float value, ImGuiSliderFlags flags = 0) {
        const auto& property = WorkbenchPresetService::valueSchema().at("properties").at(key);
        const auto widget = std::string("graph.post.") + key;
        ui::ScopedId scope(key);
        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-1.F);
        if (ImGui::SliderFloat("##value", &value, property.at("minimum").get<float>(),
                               property.at("maximum").get<float>(), "%.2f", ImGuiSliderFlags_AlwaysClamp | flags)) {
            post.values[key] = value;
            post.mergeKey = widget;
        }
        observe(widget);
        if (ImGui::IsItemDeactivatedAfterEdit()) post.endDrag = true;
    }

    void effectToggle(const char* key, const char* label, bool value) {
        if (ImGui::Checkbox(label, &value)) post.values[key] = value;
        observe(std::string("graph.post.") + key);
    }

    void lensControls() {
        ui::ScopedDisabled lock(session.playing() || session.building());
        const auto lens = session.workbenchPresets().controls(session.context()).lens;
        ImGui::SeparatorText("Screen Lens");
        const auto order = [&](bool first, const char* label) {
            const bool selected = lens.weatherFirst == first;
            if (ui::button(label, {ui::ButtonVariant::Toolbar, selected}) && !selected)
                post.values["lensWeatherFirst"] = first;
            observe(first ? "graph.post.weatherFirst" : "graph.post.defocusFirst");
        };
        order(false, "Defocus > Weather");
        ui::nextToolbarItem(ui::buttonWidth("Weather > Defocus"));
        order(true, "Weather > Defocus");
        effectSlider("lensRain", "Raindrops", lens.rain);
        effectSlider("lensRipple", "Ripple", lens.ripple);
        effectSlider("lensRadius", "Defocus (px)", lens.radius);
        effectSlider("lensFocus", "Focus (m)", lens.focus, ImGuiSliderFlags_Logarithmic);
        effectSlider("lensRange", "Range (m)", lens.range, ImGuiSliderFlags_Logarithmic);
    }

    void postControls(bool grade) {
        ui::ScopedDisabled lock(session.playing() || session.building());
        auto& service = session.workbenchPresets();
        const auto settings = service.controls(session.context());
        ImGui::SeparatorText("Viewport Output");
        const auto view = [&](const char* key, const char* label, bool first = false) {
            if (!first) ui::nextToolbarItem(ui::buttonWidth(label));
            const bool selected = service.postView() == key;
            if (ui::button(label, {ui::ButtonVariant::Toolbar, selected}) && !selected) post.view = key;
            observe(std::string("graph.post.view.") + key);
        };
        view("output", "Final", true);
        view("scene", "Scene");
        view("bloom", "Bloom");
        if (grade) {
            view("tone", "Tone");
            view("preLut", "Before LUT");
        }
        ImGui::SeparatorText("Effects");
        effectToggle("bloomEnabled", "Enable Bloom", settings.bloom.enabled);
        {
            ui::ScopedDisabled disabled(!settings.bloom.enabled);
            effectSlider("bloomSoftKnee", "Soft Knee", settings.bloom.softKnee);
            effectSlider("bloomScatter", "Scatter", settings.bloom.scatter.value_or(.6F));
        }
        if (grade) {
            effectToggle("toneMapping", "Tone Mapping", settings.grade.toneMappingEnabled);
            effectSlider("lutContribution", "LUT Mix", settings.grade.lutContribution);
        }
    }

    void pass(Id id) {
        const auto& p = graph.passes.at(id);
        ImGui::TextWrapped("%s", p.name.c_str());
        const bool grade = p.name == "post-process-grade" || (p.name == "post-process-hud" &&
            std::none_of(graph.executionOrder.begin(), graph.executionOrder.end(),
                         [&](Id passId) { return graph.passes.at(passId).name == "post-process-grade"; }));
        if (grade || p.name.rfind("bloom-level-", 0) == 0) postControls(grade);
        if (grade || p.name.rfind("lens-", 0) == 0) lensControls();
        if (p.name.rfind("layered-2d-", 0) == 0) {
            ImGui::BeginDisabled(session.playing() || session.building());
            const auto channel = [&](const char* name, const char* key, unsigned view) {
                if (view) ui::nextToolbarItem(ui::buttonWidth(name));
                if (ui::button(name)) layeredView = view;
                observe(key);
            };
            channel("Composite", "graph.layered.composite", 0);
            channel("Before Weather", "graph.layered.beforeWeather", 1);
            channel("Albedo", "graph.layered.albedo", 2);
            channel("Normals", "graph.layered.normals", 3);
            channel("Mask", "graph.layered.mask", 4);
            channel("Depth", "graph.layered.depth", 5);
            const auto settings = session.workbenchPresets().controls(session.context());
            if (p.name == "layered-2d-lighting" || p.name == "layered-2d-previous") {
                effectSlider("layeredLight", "2D Lighting", settings.layered.light);
                effectSlider("layeredBlur", "Defocus", settings.layered.blur);
            } else {
                effectSlider("layeredWeather", "Weather", settings.layered.weather);
            }
            for (const auto& provider : session.plugins().views().renderInspector.entries())
                provider.second([&](const std::string& key) { observe("graph." + key); });
            ImGui::EndDisabled();
        }
        field("Type", graphview::passType(p));
        const bool compute = p.requestedQueue == RenderGraphQueue::AsyncCompute;
        field("Queue", !compute ? "Graphics" : graph.splitQueues ? "AsyncCompute" : "Graphics (fallback)");
        field("Order", optionalNumber(p.position));
        if (p.groupId) {
            for (const auto& group : graph.groups) {
                if (group.id != *p.groupId) continue;
                field("Group", std::string(graphview::groupMode(group.mode)) + "   /   " + group.name);
                field(group.mode == PassGroupMode::SubpassGroup ? "Subpass" : "Member", optionalNumber(p.subpassIndex));
            }
        }
        const auto stats = session.renderTelemetry().statistics(id);
        if (ImGui::BeginTable("##timings", 3, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings)) {
            const auto column = [](const char* label, float value) {
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", label);
                ImGui::TextUnformatted(graphview::duration(value).c_str());
            };
            column("GPU now", stats.current);
            column("Mean", stats.mean);
            column("P95", stats.p95);
            ImGui::EndTable();
        }
        const auto list = [&](const char* title, const std::vector<Id>& ids) {
            ImGui::SeparatorText(title);
            if (ids.empty()) ImGui::TextDisabled("None");
            for (auto resource : ids) resourceLink(resource);
        };
        list("Reads", p.reads);
        list("Writes", p.writes);
        handoffs(id, {});
        ImGui::SeparatorText("Connections");
        for (Id i = 0; i < graph.edges.size(); ++i) {
            const auto& edge = graph.edges[i];
            if (edge.from == id || edge.to == id) edgeLink(i);
        }
        barriers(id, {});
    }

    void resource(Id id) {
        const auto& r = graph.resources.at(id);
        ImGui::TextWrapped("%s", r.name.c_str());
        if (r.name == "layered-2d-radiance") {
            ImGui::BeginDisabled(session.playing() || session.building());
            if (ui::button("Preview in Viewport", {ui::ButtonVariant::Primary})) layeredView = 1;
            observe("graph.layered.preview");
            for (const auto& provider : session.plugins().views().renderInspector.entries())
                provider.second([&](const std::string& key) { observe("graph." + key); });
            ImGui::EndDisabled();
        }
        if (session.renderTelemetry().canPreview(id)) {
            if (ui::button("Preview in Viewport", {ui::ButtonVariant::Primary})) preview = id;
            observe("graph.preview");
        }
        field("Type", graphview::resourceType(r.kind));
        field("Transient", r.transient ? "Yes" : "No");
        field("Output", r.output ? "Yes" : "No");
        field("Lifetime", optionalNumber(r.firstUse) + " -> " + optionalNumber(r.lastUse));
        field("Alias slot", optionalNumber(r.slot));
        field("Handoff", optionalNumber(r.handoff));
        if (r.firstUse) passLink(graph.executionOrder.at(*r.firstUse), "First   ");
        if (r.lastUse) passLink(graph.executionOrder.at(*r.lastUse), "Last   ");
        if (r.handoff) passLink(*r.handoff, "Handoff   ");
        handoffs({}, id);
        barriers({}, id);
    }

    void draw() {
        const auto selection = canvas;
        const bool node = selection.selectedNode < graph.passes.size();
        const bool edge = selection.selectedEdge < graph.edges.size();
        const bool item = selection.selectedResource < graph.resources.size();
        if (!selection.search.empty() || !(node || edge || item)) return overview(selection.search);
        const auto id = node ? selection.selectedNode : edge ? selection.selectedEdge : selection.selectedResource;
        ImGui::TextColored(ui::graphColor(Tone::Accent), "%s   #%u", node ? "Pass" : edge ? "Edge" : "Resource", id);
        ImGui::SameLine();
        if (ImGui::SmallButton("Overview")) clearSelection(canvas);
        observe("graph.overview");
        if (node) return pass(id);
        if (!edge) return resource(id);
        const auto& e = graph.edges.at(id);
        ImGui::TextWrapped("%s", graphview::dependency(e.kind));
        field("Sync", graphview::synchronization(e.sync));
        passLink(e.from, "From   ");
        passLink(e.to, "To   ");
        if (e.resource) {
            ImGui::SeparatorText("Resource");
            resource(*e.resource);
        } else ImGui::TextDisabled("No associated resource");
    }
};

bool measured(float value) { return std::isfinite(value) && value >= 0; }

void measurement(const TimingStats* values, bool delta = false, const TimingStats* baseline = nullptr) {
    if (!values || !measured(values->median) || !measured(values->p95)) {
        ImGui::TextDisabled("--");
        return;
    }
    if (!delta) ImGui::Text("%.3f / %.3f", values->median, values->p95);
    else if (!baseline || !measured(baseline->median) || !measured(baseline->p95)) ImGui::TextDisabled("--");
    else {
        const float difference = values->median - baseline->median;
        const auto tone = difference > 0 ? Tone::Amber : difference < 0 ? Tone::Accent : Tone::Neutral;
        ImGui::TextColored(ui::graphColor(tone), "%+.3f / %+.3f", difference, values->p95 - baseline->p95);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Median  %.3f ms\nP95  %.3f ms", values->median, values->p95);
}

std::optional<unsigned> comparison(const std::vector<TelemetryPin>& pins, const TelemetryPin& live,
                                   bool frozen, const Observe& observe, float dpi) {
    struct Column {
        std::string title;
        const TelemetryPin* sample;
        std::optional<unsigned> pin;
    };
    std::vector<Column> columns;
    if (!pins.empty()) columns.push_back({"Baseline", &pins.front(), 0});
    columns.push_back({frozen ? "Frozen" : "Live", &live, {}});
    for (unsigned i = 1; i < pins.size(); ++i)
        columns.push_back({"Pin " + std::to_string(i + 1), &pins[i], i});

    std::optional<unsigned> remove;
    ImGui::SeparatorText("Snapshot Comparison");
    const auto size = ImGui::GetContentRegionAvail();
    if (size.x < 1 || size.y < 1) return {};
    const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoSavedSettings |
                       ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("##comparison", static_cast<int>(columns.size()) + 1, flags, size)) return {};
    const float first = std::min(137.F * dpi, size.x * .43F);
    const auto& style = ImGui::GetStyle();
    const float padding = 2 * style.CellPadding.x * static_cast<float>(columns.size() + 1);
    const float usable = size.x - first - padding - style.ScrollbarSize - 4 * dpi;
    const float width = std::max(118.F * dpi, usable / static_cast<float>(columns.size()));
    ImGui::TableSetupColumn("Median / P95   ms", ImGuiTableColumnFlags_WidthFixed, first);
    for (const auto& col : columns) ImGui::TableSetupColumn(col.title.c_str(), ImGuiTableColumnFlags_WidthFixed, width);
    ImGui::TableSetupScrollFreeze(1, 1);
    ImGui::TableHeadersRow();
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("Condition");
    for (const auto& col : columns) {
        if (!ImGui::TableNextColumn()) continue;
        const auto& condition = col.sample->condition;
        ImGui::TextUnformatted(shortLabel(condition).c_str());
        tooltip(condition);
        if (col.pin) {
            ui::ScopedId id(static_cast<int>(*col.pin));
            if (ImGui::SmallButton("Remove")) remove = *col.pin;
            observe("graph.unpin." + std::to_string(*col.pin));
        }
    }
    const auto summary = [&](const char* label, TimingStats TelemetryPin::* member) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(label);
        for (const auto& col : columns)
            if (ImGui::TableNextColumn()) measurement(&(col.sample->*member));
    };
    summary("GPU Frame", &TelemetryPin::gpuFrame);
    summary("GPU Local", &TelemetryPin::gpuLocal);
    summary("CPU Record", &TelemetryPin::cpuRecord);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("CPU scope");
    for (const auto& col : columns)
        if (ImGui::TableNextColumn()) ImGui::TextDisabled("%s", col.sample->localRecording ? "Local passes" : "Full frame");

    // Align names and occurrences across different topologies. Absent passes have no delta.
    using PassKey = std::pair<std::string, unsigned>;
    std::map<PassKey, std::vector<const TimingStats*>> rows;
    for (std::size_t c = 0; c < columns.size(); ++c) {
        std::map<std::string, unsigned> counts;
        for (const auto& [name, stats] : columns[c].sample->passes) {
            auto& row = rows[{name, ++counts[name]}];
            row.resize(columns.size());
            row[c] = &stats;
        }
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextColored(ui::graphColor(Tone::Violet), "Pass timings");
    for (std::size_t c = 0; c < columns.size(); ++c)
        if (ImGui::TableNextColumn()) ImGui::TextDisabled("%s", c == 0 ? "Absolute" : "vs. baseline");
    for (const auto& [key, row] : rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const auto label = key.first + (key.second > 1 ? " #" + std::to_string(key.second) : "");
        ImGui::TextUnformatted(shortLabel(label).c_str());
        tooltip(label);
        for (std::size_t c = 0; c < row.size(); ++c)
            if (ImGui::TableNextColumn()) measurement(row[c], c != 0, row[0]);
    }
    ImGui::EndTable();
    return remove;
}

void topPasses(const FrameRenderTelemetry& frame, const Observe& observe) {
    std::vector<Id> passes;
    float total = 0;
    for (auto id : frame.graph.executionOrder) {
        if (id >= frame.passMs.size() || !measured(frame.passMs[id])) continue;
        total += frame.passMs[id];
        passes.push_back(id);
    }
    std::stable_sort(passes.begin(), passes.end(), [&](Id a, Id b) { return frame.passMs[a] > frame.passMs[b]; });
    ImGui::SeparatorText("Top Passes");
    tooltip("Share of timed pass work. Overlapping queues can exceed frame time.");
    if (passes.empty()) ImGui::TextWrapped("Waiting for GPU timestamps");
    for (std::size_t i = 0; i < std::min<std::size_t>(passes.size(), 10); ++i) {
        const auto id = passes[i];
        const auto& pass = frame.graph.passes.at(id);
        ui::telemetryBar(pass.name.c_str(), frame.passMs[id], total,
                         pass.requestedQueue == RenderGraphQueue::AsyncCompute ? Tone::Violet : Tone::Accent);
        observe("graph.rank." + std::to_string(id));
    }
}

std::optional<unsigned> telemetry(EditorSession& session, const FrameRenderTelemetry& frame,
                                  const Observe& observe, float dpi) {
    const auto& t = session.renderTelemetry();
    const auto space = ImGui::GetContentRegionAvail();
    const float height = std::max(156 * dpi, space.y);
    const bool stacked = space.x < 455 * dpi;
    const bool wide = space.x >= 880 * dpi;
    const float width = stacked ? 0.F : std::clamp(.26F * space.x, 155 * dpi, 275 * dpi);
    {
        ui::ChildScope history("##history", {width, height}, ImGuiChildFlags_Borders);
        if (history) {
            ImGui::SeparatorText("Last 180 Frames");
            const float row = ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().ItemSpacing.y;
            const float chart = std::clamp(ImGui::GetContentRegionAvail().y / 3 - row, 22 * dpi, 90 * dpi);
            ui::telemetryPlot("GPU Frame", t.gpuFrame(), Tone::Accent, chart);
            observe("graph.gpu-frame");
            ui::telemetryPlot("GPU Local", t.gpuLocal(), Tone::Violet, chart);
            observe("graph.gpu-local");
            ui::telemetryPlot(frame.localRecording ? "CPU Record (local)" : "CPU Record (frame)",
                              t.cpuRecord(), Tone::Amber, chart);
            observe("graph.cpu-record");
            if (!wide) topPasses(frame, observe);
        }
    }
    if (wide) {
        ImGui::SameLine();
        ui::ChildScope ranking("##ranked", {std::min(245.F * dpi, space.x * .22F), height}, ImGuiChildFlags_Borders);
        if (ranking) topPasses(frame, observe);
    }
    if (!stacked) ImGui::SameLine();
    ui::ChildScope comparisons("##pins", {0, height}, ImGuiChildFlags_Borders,
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!comparisons) return {};
    return comparison(t.pins(), t.currentPin(), t.state().frozen, observe, dpi);
}

std::string inspectorId(const Canvas& state) {
    if (!state.search.empty()) return "##matches";
    if (state.selectedNode != ui::noGraphId) return "##pass-" + std::to_string(state.selectedNode);
    if (state.selectedResource != ui::noGraphId) return "##resource-" + std::to_string(state.selectedResource);
    if (state.selectedEdge != ui::noGraphId) return "##edge-" + std::to_string(state.selectedEdge);
    return "##overview";
}

void graphArea(const FrameRenderTelemetry& frame, Inspector& inspector, float dpi,
               bool autoFit, std::string& mergeKey) {
    const auto available = ImGui::GetContentRegionAvail();
    if (available.x < 1 || available.y < 1) return;
    const bool stacked = available.x < 520 * dpi;
    const auto gap = ImGui::GetStyle().ItemSpacing;
    const auto origin = ImGui::GetCursorScreenPos();
    const float panelWidth = stacked ? available.x : std::clamp(available.x * .32F, 240 * dpi, 360 * dpi);
    const float panelHeight = stacked ? std::max(100.F * dpi, available.y * .43F) : available.y;
    const float width = stacked ? available.x : available.x - panelWidth - gap.x;
    const float height = stacked ? std::max(110.F * dpi, available.y - panelHeight - gap.y) : available.y;
    auto& state = inspector.canvas;

    // Resolve inspector navigation before drawing so a list click and the resulting
    // focus are one undoable operation, even in the vertically stacked layout.
    ImGui::SetCursorScreenPos(stacked ? ImVec2{origin.x, origin.y + height + gap.y}
                                      : ImVec2{origin.x + width + gap.x, origin.y});
    {
        ui::ChildScope drawer(inspectorId(state).c_str(), {panelWidth, panelHeight}, ImGuiChildFlags_Borders);
        if (drawer) {
            if (mergeKey == "graph.search") ImGui::SetScrollY(0);
            inspector.draw();
        }
    }
    ImGui::SetCursorScreenPos(origin);
    ui::ChildScope region("##graph-region", {width, height}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!region) return;
    const auto data = graphview::project(frame.graph, frame.passMs, inspector.filters);
    const bool footer = height > 120 * dpi;
    const ImVec2 size{width, height - (footer ? ImGui::GetTextLineHeightWithSpacing() : 0)};
    if (autoFit && state == Canvas{}) state = graphview::initialCamera(data, {width / dpi, size.y / dpi});
    auto next = ui::NodeGraphCanvas::draw("##graph", data, state, size);
    inspector.observe("graph.canvas");
    if (ImGui::IsItemDeactivated() &&
        (ImGui::IsMouseReleased(ImGuiMouseButton_Middle) || ImGui::IsMouseReleased(ImGuiMouseButton_Right)))
        inspector.session.edit("history.end-edit");
    if (ImGui::IsItemClicked()) next.search.clear();
    if (next != state && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
                          ImGui::IsMouseDragging(ImGuiMouseButton_Right))) mergeKey = "graph.pan";
    else if (next != state && ImGui::GetIO().MouseWheel != 0) mergeKey = "graph.zoom";
    state = std::move(next);
    if (footer) {
        ImGui::TextDisabled("#%llu    %u x %u    /    %s    /    %zu passes    /    %.0f%%    /    %s",
                            static_cast<unsigned long long>(frame.submission), frame.width, frame.height,
                            frame.path.c_str(), data.nodes.size(), state.zoom * 100, frame.pipeline.c_str());
        tooltip(frame.condition + "\nMiddle or right drag to pan. Scroll to zoom. Double-click a card to focus.");
        inspector.observe("graph.summary");
        if (inspector.filters.barriers && width - ImGui::GetItemRectSize().x > 310 * dpi) {
            const auto key = [](Tone tone, const char* label, const char* hint) {
                ImGui::SameLine(0, 12 * ImGui::GetStyle().FontScaleDpi);
                ImGui::TextColored(ui::graphColor(tone), "%s", label);
                tooltip(hint);
            };
            key(Tone::Accent, "RAW", "Read after write");
            key(Tone::Amber, "WAR", "Write after read");
            key(Tone::Rose, "WAW", "Write after write");
            if (!data.groups.empty()) {
                key(Tone::Violet, "Subpass", "Subpass dependency");
                key(Tone::Amber, "DRLR", "Local read by region");
            }
        }
    }
}

} // namespace

void ImGuiEditorLayer::drawRenderGraphPanel() {
    const auto& t = session_->renderTelemetry();
    const auto& current = t.state();
    const auto* frame = t.latest();
    const auto metrics = ui::UiMetrics::fromScale(dpi_);
    const float dpi = metrics.scale;
    const auto width = ImGui::GetContentRegionAvail().x;
    const Observe observe = [this](const std::string& id) { observeWidget(id); };
    ui::ScopedStyle compact;
    compact.variable(ImGuiStyleVar_FramePadding, {7 * dpi, 4 * dpi})
           .variable(ImGuiStyleVar_ItemSpacing, {6 * dpi, 4 * dpi})
           .variable(ImGuiStyleVar_SeparatorTextPadding, {0, 3 * dpi});

    auto canvas = current.canvas;
    graphview::Filters filters{current.buffers, current.transients, current.barriers, current.groups};
    auto changes = nlohmann::json::object();
    std::string mergeKey;
    std::optional<unsigned> remove;
    std::optional<Id> preview;
    std::optional<unsigned> layeredView;
    PostEdits post;
    bool pin = false, autoFit = true, first = true;
    const auto action = [&](const char* key, const char* label, const char* hint,
                            bool selected = false, bool disabled = false) {
        if (!first) ui::nextToolbarItem(ui::buttonWidth(label));
        first = false;
        const bool clicked = ui::button(label, {ui::ButtonVariant::Toolbar, selected, disabled, hint});
        observeWidget(key);
        return clicked;
    };
    if (!current.telemetry) {
        char search[181]{};
        std::copy_n(canvas.search.data(), std::min(canvas.search.size(), sizeof(search) - 1), search);
        ImGui::SetNextItemWidth(std::clamp(width * .23F, 145 * dpi, 255 * dpi));
        if (ImGui::InputTextWithHint("##search", "Find pass or resource", search, sizeof(search))) {
            canvas.search = search;
            canvas.focus = canvas.search.empty() ? Focus::FitAll : Focus::Search;
            mergeKey = "graph.search";
        }
        observeWidget("graph.search");
        if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        first = false;
    }
    if (action("graph.freeze", current.frozen ? ui::tr("Resume Graph") : ui::tr("Freeze Graph"),
               current.frozen ? ui::tr("Resume graph capture and timing histories") : ui::tr("Pause graph capture and timing histories"),
               current.frozen, !frame && !current.frozen)) changes["frozen"] = !current.frozen;
    const auto mode = session_->workbenchPresets().layeredView().value_or(session_->context().renderSettings().layered.view);
    const bool inspectingLayer = mode > 0 && mode < 6;
    if (session_->workbenchPresets().postView() != "output" || inspectingLayer) {
        if (action("graph.post.restore", "Final Output", "Show the final viewport composition", false,
                   session_->playing() || session_->building())) {
            post.view = "output";
            if (inspectingLayer) layeredView = 0;
        }
    }
    if (frame && !current.telemetry && (mode == 6 || std::any_of(frame->graph.passes.begin(),
            frame->graph.passes.end(), [](const auto& pass) { return pass.name == "layered-2d-lighting"; }))) {
        if (action("graph.layered.toggle", "2D Layers", "Toggle 2D lighting and composition", mode != 6,
                   session_->playing() || session_->building())) layeredView = mode == 6 ? 0u : 6u;
    }
    if (!current.telemetry) {
        if (action("graph.fit", "Fit All", "Fit all active passes", false, !frame)) {
            canvas.focus = Focus::FitAll;
            autoFit = false;
        }
        const bool selected = canvas.selectedNode != ui::noGraphId || canvas.selectedResource != ui::noGraphId ||
                              canvas.selectedEdge != ui::noGraphId;
        if (action("graph.focus", "Focus", "Focus selected item or first search result", false,
                   !frame || (!selected && canvas.search.empty())))
            canvas.focus = canvas.search.empty() ? Focus::Selected : Focus::Search;
        if (action("graph.filters", "Filters", "Choose visible resources, barriers and groups"))
            ImGui::OpenPopup("##filters");
        if (ImGui::BeginPopup("##filters")) {
            const auto toggle = [&](const char* key, const char* name, bool& enabled) {
                if (ImGui::Checkbox(name, &enabled)) changes[key] = enabled;
                observeWidget(std::string("graph.") + key);
            };
            toggle("buffers", "Buffers", filters.buffers);
            toggle("transients", "Transient Resources", filters.transients);
            toggle("barriers", "Barriers", filters.barriers);
            tooltip("Show hazard colors and barrier details. Dependencies remain connected.");
            toggle("groups", "Pass Groups", filters.groups);
            ImGui::Separator();
            bool clean = session_->projectCleanViewport(current.clean);
            toggle("clean", ui::tr("Hide Viewport Toolbar"), clean);
            ImGui::EndPopup();
        }
        if (frame && (filters.buffers != current.buffers || filters.transients != current.transients ||
                      filters.groups != current.groups)) {
            const auto& graph = frame->graph;
            const auto resource = canvas.selectedEdge < graph.edges.size() ?
                graph.edges[canvas.selectedEdge].resource.value_or(ui::noGraphId) : canvas.selectedResource;
            if (!canvas.search.empty()) canvas.focus = Focus::Search;
            else if (!selected || (resource < graph.resources.size() && !graphview::visible(graph.resources[resource], filters)))
                canvas = {};
            else canvas.focus = Focus::Selected;
        }
    }
    if (action("graph.hud", ui::tr("HUD"), ui::tr("Show viewport resolution, render path and GPU timings"), current.hud))
        changes["hud"] = !current.hud;
    if (action("graph.telemetry", current.telemetry ? ui::tr("Render Graph") : ui::tr("Live Telemetry"),
               ui::tr("Switch between graph inspection and frame history"))) changes["telemetry"] = !current.telemetry;
    if (current.telemetry || width >= 800 * dpi)
        pin = action("graph.pin", "Pin Snapshot", t.pins().size() >= 4 ? "Remove a pin before adding another" :
                     "Pin this condition and compare median and P95 in Live Telemetry", false, !frame || t.pins().size() >= 4);
    if ((current.telemetry && width >= 660 * dpi) || (!t.pins().empty() && width >= 930 * dpi)) {
        ImGui::SameLine();
        ImGui::TextDisabled("%zu / 4 pinned", t.pins().size());
    }

    if (!frame) {
        ui::emptyState("Waiting for a completed frame", "The first graph and GPU timestamps arrive after submission.");
    } else if (current.telemetry) {
        remove = telemetry(*session_, *frame, observe, dpi);
    } else {
        Inspector inspector{*session_, frame->graph, filters, observe, canvas, post};
        graphArea(*frame, inspector, dpi, autoFit, mergeKey);
        preview = inspector.preview;
        if (inspector.layeredView) {
            layeredView = inspector.layeredView;
            if (session_->workbenchPresets().postView() != "output") post.view = "output";
        }
    }

    // No edit can invalidate a borrowed capture, comparison column or lookup during traversal.
    if (canvas != current.canvas) {
        if (current.canvas.focus != Focus::None && canvas.focus == Focus::None &&
            changes.empty() && mergeKey.empty() && autoFit &&
            !ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsKeyPressed(ImGuiKey_Enter))
            session_->edit("graph.initialize", {{"canvas", encodeCanvas(canvas)}});
        else changes["canvas"] = encodeCanvas(canvas);
    }
    if (!changes.empty()) session_->edit("graph.view", std::move(changes), std::move(mergeKey));
    if (preview) session_->edit("graph.preview", {{"resource", *preview}});
    if (post.view) session_->edit("workbench.post.view", {{"view", *post.view}});
    if (!post.values.empty()) session_->edit("workbench.preview", {{"values", std::move(post.values)}}, post.mergeKey);
    if (post.endDrag) session_->edit("history.end-edit");
    if (layeredView) {
        if (*layeredView != 6 && session_->viewportDiagnosticMode().value_or(0))
            session_->edit("viewport.diagnostic-mode", {{"value", -1}});
        session_->edit("workbench.preview", {{"values", {{"layeredView", *layeredView}}}});
    }
    if (remove) session_->edit("graph.unpin", {{"index", *remove}});
    if (pin) session_->edit("graph.pin");
}

} // namespace azurerender
#else
namespace azurerender {
void ImGuiEditorLayer::drawRenderGraphPanel() {}
}
#endif
