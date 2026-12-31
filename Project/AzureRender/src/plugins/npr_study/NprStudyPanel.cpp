#include "NprStudy.hpp"
#include "editor/shell/EditorChrome.hpp"
#include "editor/EditorSession.hpp"
#include "editor/PanelContext.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "foundation/Environment.hpp"
#include "ui/AppChrome.hpp"
#include "ui/Widgets.hpp"
#include "ui/Containers.hpp"
#include "ui/UiScopes.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace azurerender {
namespace {
using ui::tr;

void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        // The right-hand controls sit against the screen edge. Keep the
        // wrapped hint outside the hovered row, including at high DPI.
        const auto* viewport = ImGui::GetMainViewport();
        const auto lower = ImGui::GetItemRectMax();
        const float gap = ImGui::GetStyle().ItemSpacing.y;
        const bool above = lower.y + 6 * ImGui::GetFontSize() > viewport->WorkPos.y + viewport->WorkSize.y;
        ImGui::SetNextWindowPos({lower.x, above ? ImGui::GetItemRectMin().y-gap : lower.y+gap},
                                ImGuiCond_Always, {1, above ? 1.F : 0.F});
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.F);
        ImGui::TextUnformatted(tr(text));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void section(const char* title) {
    ui::ScopedStyle style;
    style.color(ImGuiCol_Text, ui::ThemeTokens::dark().accent);
    ImGui::SeparatorText(tr(title));
}

void timingRow(const char* label, const NprStudy::Metrics& values, const char* help) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(tr(label));
    hint(help);
    ImGui::TableSetColumnIndex(1);
    if (values.frames) ImGui::Text("%.3f", values.median); else ImGui::TextDisabled("--");
    ImGui::TableSetColumnIndex(2);
    if (values.frames) ImGui::Text("%.3f", values.p95); else ImGui::TextDisabled("--");
}

void timingTable(const NprStudy& study) {
    ImGui::TextDisabled(tr("%u x %u  /  last %u frames"), study.sampleWidth(), study.sampleHeight(), study.sampleFrames());
    if (ImGui::BeginTable("##timings", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn(tr("ms"), ImGuiTableColumnFlags_WidthStretch, 2.2F);
        ImGui::TableSetupColumn(tr("Median"), ImGuiTableColumnFlags_WidthStretch, 1.F);
        ImGui::TableSetupColumn(tr("P95"), ImGuiTableColumnFlags_WidthStretch, 1.F);
        ImGui::TableHeadersRow();
        timingRow("GPU Frame", study.frameGpu(),
                  "Full GPU frame including shadows, opaque shading, outlines and UI. Editor loop intervals are separate.");
        timingRow("GPU Local (P1+P2)", study.gpu(), "GPU time for main material draws and local lighting only.");
        timingRow("CPU Record (local)", study.cpu(), "CPU time recording commands for material and local lighting.");
        ImGui::EndTable();
    }
}

// Keep the automation IDs tied to the renderer's layer numbers, independent of presentation order.
struct Stage { unsigned layer; const char* label; const char* help; };
constexpr Stage stages[] = {
    {0, "Shaded Output", "View the completed scene with local lighting and post-processing."},
    {1, "Pass 1: Material", "Inspect shaded material before local lighting. This is not a raw color texture."},
    {3, "Pass 2: Local Lighting", "Isolate the light bands and edge highlights added in the second pass."},
    {2, "Surface Normals", "Inspect surface directions used by lighting and crease detection."},
    {4, "Scene Depth", "Inspect camera depth used for crease detection."},
    {5, "Crease Mask", "Inspect internal edges detected from neighboring normals and depths."}
};
} // namespace

void drawStudyToolbar(EditorSession& session, const EditorPanelUi& uiState) {
    auto& workspace = session.workspace();
    const auto& observe = uiState.observe;
    const auto* vp = ImGui::GetMainViewport();
    const auto layout = EditorWorkspace::layout(vp->Size.x, vp->Size.y, uiState.dpi,
        session.settings().get("editor.compact").get<bool>());
    constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
    const auto bar = [&](const char* id, float y, float height, ImGuiWindowFlags extra) {
        ImGui::SetNextWindowPos({vp->Pos.x,vp->Pos.y+y});
        ImGui::SetNextWindowSize({vp->Size.x,height});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1,1});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
        ImGui::Begin(id,nullptr,flags|extra);
        ImGui::PopStyleVar(2);
    };
    const auto item = [&](const char* label,EditorCommand command) {
        if (ImGui::MenuItem(tr(label),nullptr,false,EditorChrome::enabled(session,command)))
            static_cast<void>(session.execute(command));
        observe(std::string("menu.")+label);
    };
    bar("###editor-menu",0,layout.menu,ImGuiWindowFlags_MenuBar);
    if (ImGui::BeginMenuBar()) {
        ImGui::TextUnformatted("Azure Studio");
        if (ImGui::BeginMenu(tr("文件"))) {
            if (ImGui::MenuItem(tr("项目中心…"))) workspace.setVisible("projects",true);
            item("Save", EditorCommand::Save);
            item("Reload", EditorCommand::Reload);
            ImGui::EndMenu();
        }
        observe("menu.File");
        if (ImGui::BeginMenu(tr("编辑"))) {
            item("Undo",EditorCommand::Undo);
            item("Redo",EditorCommand::Redo);
            item("Reload Assets",EditorCommand::ReloadAssets);
            if (ImGui::MenuItem(tr("项目设置…"))) workspace.showSettings(EditorSettingsPage::Project);
            if (ImGui::MenuItem(tr("个人偏好…"))) workspace.showSettings(EditorSettingsPage::Preferences);
            ImGui::EndMenu();
        }
        observe("menu.Edit");
        if (ImGui::BeginMenu(tr("Preview"))) {
            item("Play",EditorCommand::Play);
            item("Simulate",EditorCommand::Simulate);
            item("Pause",EditorCommand::Pause);
            item("Step",EditorCommand::Step);
            item("Stop",EditorCommand::Stop);
            if (ImGui::MenuItem(tr("发布项目"))) session.edit("workspace.panel",{{"id","build"},{"visible",true}});
            observe("menu.Publish");
            ImGui::EndMenu();
        }
        observe("menu.Preview");
        if (ImGui::BeginMenu(tr("窗口"))) {
            for (const auto& panel : workspace.panels()) {
                const auto label = EditorChrome::panelLabel(session,panel);
                if (ImGui::MenuItem(tr(label.c_str()),nullptr,panel.visible))
                    session.edit("workspace.panel",{{"id",panel.id},{"visible",!panel.visible}});
                observe("panel."+panel.id);
            }
            ImGui::EndMenu();
        }
        observe("menu.View");
        ImGui::EndMenuBar();
    }
    ImGui::End();
    bar("###editor-toolbar",layout.menu,layout.toolbar,0);
    const auto button = [&](const char* label,const char* id,bool selected=false) {
        const auto clicked=ui::button(tr(label),{ui::ButtonVariant::Toolbar,selected});
        observe(id);
        return clicked;
    };
    if (button(session.context().dirty() ? "保存" : "已保存","save",session.context().dirty()))
        static_cast<void>(session.execute(EditorCommand::Save));
    const char* focus = "Study Focus";
    const char* workbench = "Render Pipeline Workbench";
    const char* reset = "Reset Layout";
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetWindowWidth();
    const float right = ImGui::GetStyle().WindowPadding.x + ui::buttonWidth(tr(reset));
    const float group = ui::buttonWidth(tr(focus)) + gap + ui::buttonWidth(tr(workbench));
    const auto start = ui::toolbarGroupStart(width,ImGui::GetItemRectMax().x-vp->Pos.x+gap,group,right+gap);
    const bool focused = workspace.presetId()=="custom" &&
        std::all_of(workspace.panels().begin(),workspace.panels().end(),[&](const auto& panel) {
            return panel.visible == (panel.id=="viewport" || workspace.projectDetail(panel.id));
        });
    ImGui::SameLine(start);
    if (button(focus,"toolbar.study-focus",focused))
        static_cast<void>(session.execute(EditorCommand::ResetLayout));
    ImGui::SameLine();
    if (button(workbench,"toolbar.workbench",workspace.presetId()=="workbench"))
        session.edit("workspace.preset",{{"id","workbench"}});
    ImGui::SameLine(std::max(start+group+gap,width-right));
    if (button(reset,"toolbar.reset-layout")) {
        const auto preset=workspace.presetId();
        if (preset=="custom") static_cast<void>(session.execute(EditorCommand::ResetLayout));
        else session.edit("workspace.preset",{{"id",preset}});
    }
    ImGui::End();
}

class StudyPanel final : public IEditorPanel {
    EditorSession* session_;
    NprStudy& view_;
public:
    StudyPanel(EditorSession& session,NprStudy& view) : session_(&session),view_(view) {}
    std::string_view id() const noexcept override { return "npr-study"; }
    std::string_view title() const noexcept override { return "NPR Study"; }
    void draw(PanelContext&) override;
};
std::unique_ptr<IEditorPanel> makeStudyPanel(EditorSession& session,NprStudy& view) {
    return std::make_unique<StudyPanel>(session,view);
}

void StudyPanel::draw(PanelContext& context) {
    auto& workspace_ = session_->workspace();
    const auto dpi_ = context.ui().dpi;
    const auto& observeWidget = context.ui().observe;
    ui::WindowScope window(tr("NPR Study###npr-study"), workspace_.open("npr-study"));
    if (!window) return;
    const auto& study = view_;
    if (!study.enabled() || session_->playing()) {
        ImGui::TextWrapped("%s", tr(!study.enabled() ? "Open a project with an npr-study.json scene list."
                                                     : "Stop game preview to use the study controls."));
        return;
    }
    const auto preview = [&](const nlohmann::json& args) { session_->edit("npr.preview", args); };
    const auto available = ImGui::GetContentRegionAvail();
    const bool compact = available.y < 632.F * dpi_;
    ui::ScopedStyle layout;
    layout.variable(ImGuiStyleVar_FramePadding, {5.F * dpi_, (compact ? 2.F : 5.F) * dpi_})
          .variable(ImGuiStyleVar_ItemSpacing, {5.F * dpi_, (compact ? 2.F : 4.F) * dpi_})
          .variable(ImGuiStyleVar_SeparatorTextPadding, {0.F, (compact ? 1.F : 4.F) * dpi_})
          .variable(ImGuiStyleVar_CellPadding, {4.F * dpi_, (compact ? 1.F : 2.F) * dpi_});
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float half = std::floor((available.x - gap) / 2.F);
    const auto button = [](const char* label, float width, bool selected = false) {
        ui::ScopedStyle state;
        if (selected) state.variable(ImGuiStyleVar_FrameBorderSize, 1.F);
        return ui::button(tr(label), {ui::ButtonVariant::Default, selected, false, {}, {width, 0}});
    };

    section("Shot");
    const unsigned columns = std::min(3U, static_cast<unsigned>(study.scenes().size()));
    const float shotWidth = std::floor((available.x + gap) / columns - gap);
    std::string next;
    ImGui::BeginGroup();
    for (unsigned i = 0; i < study.scenes().size(); ++i) {
        if (i % columns) ImGui::SameLine();
        const auto& scene = study.scenes()[i];
        ui::ScopedId id(static_cast<int>(i));
        if (button(scene.label.c_str(), shotWidth, i == study.index()) && i != study.index()) next = scene.file;
        observeWidget("npr.scene." + std::to_string(i));
        if (ui::buttonWidth(tr(scene.label.c_str())) > shotWidth) hint(scene.label.c_str());
    }
    ImGui::EndGroup();
    observeWidget("npr.scenes");
    if (!next.empty()) {
        session_->edit("document.open", {{"path", next}});
        return;
    }
    if (!study.active()) return;
    const auto& overrides = session_->workbenchPresets();
    const auto& pipeline = overrides.pipeline(context.view().renderSettings());
    if (!pipeline || pipeline->pipelineId != "character.npr") {
        ImGui::TextWrapped("%s", tr("This scene needs the character.npr pipeline."));
        return;
    }

    if (button(study.frozen() ? "Play Anim" : "Pause Anim", half)) preview({{"frozen", !study.frozen()}});
    observeWidget("npr.freeze");
    ImGui::SameLine();
    if (button("Reset Camera & Pose", half)) preview({{"home", true}});
    observeWidget("npr.reset");
    if (study.frozen()) {
        float seconds = static_cast<float>(study.time());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##pose", &seconds, 0, static_cast<float>(study.current().seconds) - .001F,
                               tr("Pose Time  %.3f s"), ImGuiSliderFlags_AlwaysClamp))
            preview({{"time", seconds}});
        observeWidget("npr.time");
    }
    if (!study.posePreset().empty() && study.showPoseToggle()) {
        const auto& subject = study.current().subject;
        const auto pose = session_->animations().previewPose(subject);
        bool active = pose && pose->id == study.posePreset();
        if (ImGui::Checkbox(tr(study.poseLabel().c_str()), &active)) {
            nlohmann::json args = {{"node", subject}};
            if (active) args["name"] = study.posePreset();
            session_->edit("animation.expression.preview", args);
        }
        observeWidget("npr.pose-preset");
    }

    section("Local Read Path (Pass 1 → Pass 2)");
    if (overrides.renderPath()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", tr("Draft Presets override"));
        ImGui::SameLine();
        if (button("Release Override", 0)) session_->edit("workbench.preview", {{"release", "renderPath"}});
        observeWidget("npr.path.release");
        hint("Restore the study path without changing other draft values.");
    }
    const auto path = overrides.renderPath();
    constexpr const char* paths[] = {"Traditional Multi-Pass", "Vulkan Subpasses", "Dynamic Local Read"};
    constexpr const char* notes[] = {"2 passes + barrier", "1 pass, 2 subpasses", "VK_KHR_..._local_read"};
    for (unsigned i = 0; i < 3; ++i) {
        const bool unavailable = i == 2 && !study.dynamicSupported();
        ui::ScopedDisabled disabled(unavailable);
        if (ImGui::RadioButton(tr(paths[i]), (path ? static_cast<unsigned>(*path) : study.path()) == i)) {
            if (path) session_->edit("workbench.preview", {{"values", {{"renderPath", i}}}});
            else preview({{"path", i}});
        }
        observeWidget("npr.path." + std::to_string(i));
        const auto* help = unavailable ? "This device does not support dynamic rendering local read."
                                      : i == 2 ? "VK_KHR_dynamic_rendering_local_read" : notes[i];
        hint(help);
        const float noteWidth = ImGui::CalcTextSize(tr(notes[i])).x;
        if (ImGui::GetContentRegionAvail().x >= noteWidth &&
            ImGui::GetItemRectSize().x + gap + noteWidth <= available.x) {
            ImGui::SameLine(ImGui::GetCursorPosX() + available.x - noteWidth);
            ImGui::TextDisabled("%s", tr(notes[i]));
            hint(help);
        }
    }

    section("Render Stage View");
    const auto external = [&] { return session_->viewportDiagnosticMode().has_value() || overrides.postView() != "output"; };
    const auto resetDiagnostics = [&] {
        if (session_->viewportDiagnosticMode()) session_->edit("viewport.diagnostic-mode", {{"value", -1}});
        if (overrides.postView() != "output") session_->edit("workbench.post.view", {{"view", "output"}});
    };
    if (external()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ui::ThemeTokens::dark().warning, "%s", tr("External diagnostic active"));
        ImGui::SameLine();
        if (button("Reset", 0)) resetDiagnostics();
        observeWidget("npr.diagnostic.reset");
    }
    unsigned cell = 0;
    for (const auto& stage : stages) {
        if (cell++ % 2) ImGui::SameLine();
        if (button(stage.label, half, !external() && study.layer() == stage.layer)) {
            resetDiagnostics();
            preview({{"layer", stage.layer}});
        }
        observeWidget("npr.layer." + std::to_string(stage.layer));
        hint(stage.help);
    }

    section("Stage Controls");
    const bool locked = external();
    const auto* resetHint = "Reset the external diagnostic or select a render stage first.";
    {
        const bool disabled = locked || !study.showsCreases();
        ui::ScopedDisabled disable(disabled);
        bool outline = study.outline();
        if (ImGui::Checkbox(tr("Inner Crease Outlines"), &outline)) preview({{"outline", outline}});
        observeWidget("npr.outline");
        hint(locked ? resetHint : "Show inner creases in shaded, material, local lighting and crease mask views.");
    }
    {
        const bool disabled = locked || !study.showsLocalLighting();
        ui::ScopedDisabled disable(disabled);
        const auto light = overrides.localLightStrength();
        float strength = light.value_or(study.strength());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##fill", &strength, 0, 2, tr("Local Lighting  %.2f"), ImGuiSliderFlags_AlwaysClamp)) {
            if (light) session_->edit("workbench.preview", {{"values", {{"localLightStrength", strength}}}},
                                      "workbench.field.localLightStrength");
            else preview({{"strength", strength}});
        }
        if (light && ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        observeWidget("npr.strength");
        hint(locked ? resetHint : disabled ? "Local lighting only affects Shaded Output and Pass 2: Local Lighting."
             : light ? "Adjust the local lighting override in Draft Presets." : "0 disables local lighting. 1 is the reference strength.");
    }
    bool clean = study.cleanView();
    if (ImGui::Checkbox(tr("Hide Viewport Toolbar"), &clean)) session_->edit("graph.view", {{"clean", clean}});
    observeWidget("npr.clean");
    hint("Hide viewport editing tools. The Render Graph HUD is independent.");

    const bool details = ImGui::CollapsingHeader(tr("Live Timings###npr-timings"));
    observeWidget("npr.metrics");
    if (details) {
        timingTable(study);
        ImGui::AlignTextToFramePadding();
        if (study.switchMs() > 0) ImGui::Text(tr("Last switch: %.1f ms"), study.switchMs());
        else ImGui::TextDisabled("%s", tr("Last switch: --"));
        hint("Time until the first frame of the selected path retires. This excludes display latency.");
        ImGui::SameLine();
        if (button("Live Telemetry ↗", -1)) {
            if (!workspace_.visible("render-graph"))
                session_->edit("workspace.preset", {{"id", "workbench"}});
            session_->edit("graph.view", {{"telemetry", true}});
            if (ImGui::FindWindowByName("Render Graph###render-graph"))
                ImGui::SetWindowFocus("Render Graph###render-graph");
        }
        observeWidget("npr.telemetry");
    }
}

}  // namespace azurerender
#endif
