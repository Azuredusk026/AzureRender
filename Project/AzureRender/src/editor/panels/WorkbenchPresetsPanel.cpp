#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <array>
#include <cmath>

namespace azurerender {
void ImGuiEditorLayer::drawWorkbenchPresetsPanel() {
    using Json = nlohmann::json;
    auto& service = session_->workbenchPresets();
    const auto& context = session_->context();
    const auto settings = service.controls(context);
    const auto& style = ImGui::GetStyle();
    const float width = ImGui::GetContentRegionAvail().x;
    const float spacing = style.ItemSpacing.x;
    const float labelWidth = ImGui::CalcTextSize("Shadow Softness").x + spacing * 1.5F;
    const bool columns = width >= labelWidth + 124.F * dpi_;
    const auto row = [&](const char* label) {
        if (columns) ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        if (columns) ImGui::SameLine(labelWidth);
        ImGui::SetNextItemWidth(-1);
    };
    const auto change = [&](const Json& values, const std::string& merge = {}) {
        session_->edit("workbench.preview", {{"values", values}}, merge);
    };
    const auto endDrag = [&] {
        if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
    };
    const auto slider = [&](const char* key, const char* label, float value, const char* format) {
        const auto& property = WorkbenchPresetService::valueSchema().at("properties").at(key);
        row(label);
        const auto id = std::string("workbench.field.") + key;
        ImGui::PushID(key);
        if (ImGui::SliderFloat("##value", &value, property.at("minimum").get<float>(),
                               property.at("maximum").get<float>(), format, ImGuiSliderFlags_AlwaysClamp))
            change({{key, value}}, id);
        observeWidget(id);
        endDrag();
        ImGui::PopID();
    };
    const auto choice = [&](const char* key, const char* label, unsigned index,
                            const auto& labels, bool requiresLocalRead = false) {
        row(label);
        ImGui::PushID(key);
        if (ImGui::BeginCombo("##value", index < labels.size() ? labels[index] : "Unavailable")) {
            for (std::size_t i = 0; i < labels.size(); ++i) {
                const bool disabled = requiresLocalRead &&
                    i == static_cast<std::size_t>(RenderSettings::RenderPath::DynamicRendering) &&
                    !service.dynamicSupported();
                ImGui::BeginDisabled(disabled);
                if (ImGui::Selectable(labels[i], index == i) && i != index) change({{key, i}});
                observeWidget(std::string("workbench.") + key + "." + std::to_string(i));
                if (disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("This device does not support dynamic rendering local read.");
                if (i == index) ImGui::SetItemDefaultFocus();
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        observeWidget(std::string("workbench.field.") + key);
        ImGui::PopID();
    };

    ui::statusText(service.active() ? "Session preview active" : "No workbench overrides",
                   service.active() ? ui::StatusKind::Info : ui::StatusKind::Neutral);
    ImGui::BeginDisabled(session_->playing() || session_->building());
    ImGui::SeparatorText("Rendering");
    const auto pipeline = settings.pipeline ? settings.pipeline->pipelineId
                                            : std::string(sceneTypeName(settings.sceneType));
    const auto& pipelines = service.pipelines();
    const auto defaults = std::find_if(pipelines.begin(), pipelines.end(),
        [&](const auto& p) { return p.pipelineId == pipeline; });
    auto selected = settings.pipeline.value_or(defaults == pipelines.end()
        ? RenderPipelineSelection{pipeline, {}} : *defaults);
    const auto setPipeline = [&](const RenderPipelineSelection& selection) {
        change({{"pipelineId", selection.pipelineId}, {"featureIds", selection.featureIds}});
    };
    row("Pipeline");
    if (ImGui::BeginCombo("##pipeline", pipeline.c_str())) {
        for (const auto& option : pipelines) {
            if (ImGui::Selectable(option.pipelineId.c_str(), option.pipelineId == pipeline)) setPipeline(option);
            observeWidget("workbench.pipeline." + option.pipelineId);
        }
        ImGui::EndCombo();
    }
    observeWidget("workbench.field.pipelineId");
    row("Features");
    const auto featureLabel = std::to_string(selected.featureIds.size()) + " enabled";
    if (ImGui::BeginCombo("##features", featureLabel.c_str())) {
        for (const auto& id : service.features()) {
            const auto found = std::find(selected.featureIds.begin(), selected.featureIds.end(), id);
            bool enabled = found != selected.featureIds.end();
            if (ImGui::Checkbox(id.c_str(), &enabled)) {
                if (enabled) selected.featureIds.push_back(id);
                else selected.featureIds.erase(found);
                setPipeline(selected);
            }
            observeWidget("workbench.feature." + id);
        }
        ImGui::EndCombo();
    }
    observeWidget("workbench.field.featureIds");
    constexpr std::array<const char*, 3> paths{"Traditional", "Subpasses", "Local Read (DRLR)"};
    constexpr std::array<const char*, 5> sampling{"Off", "Edge Adaptive", "Supersampling 2x", "Temporal", "MSAA"};
    constexpr std::array<const char*, 3> skies{"Procedural", "Environment", "Solid Color"};
    choice("renderPath", "Render Path", static_cast<unsigned>(settings.renderPath), paths, true);
    choice("antiAliasing", "Anti-Aliasing", settings.antiAliasing, sampling);
    ImGui::SeparatorText("Appearance");
    slider("localLightStrength", "Local Light", settings.localLightStrength, "%.2f");
    slider("outline", "Outline", settings.outline.strength, "%.2f");
    slider("shadowRadius", "Shadow Softness", settings.shadow.maximumFilterRadiusTexels, "%.1f texels");
    slider("exposure", "Exposure", settings.grade.exposureEv, "%+.2f EV");
    choice("skyMode", "Sky Mode", static_cast<unsigned>(settings.sky.mode), skies);
    if (settings.sky.mode == SkyMode::Solid) {
        row("Sky Color");
        auto color = settings.sky.color;
        if (ImGui::ColorEdit3("##skyColor", color.data(), ImGuiColorEditFlags_Float))
            change({{"skyColor", color}}, "workbench.field.skyColor");
        observeWidget("workbench.field.skyColor");
        endDrag();
    }
    slider("skyIntensity", "Sky Intensity", settings.sky.intensity, "%.2f");
    if (settings.sky.mode != SkyMode::Solid)
        slider("skyRotation", "Sky Rotation", settings.sky.rotationDegrees, "%.1f deg");
    const auto button = [&](const char* label, const char* id, float size, bool disabled,
                            ui::ButtonVariant variant = ui::ButtonVariant::Default, const char* hint = "") {
        const bool clicked = ui::button(label, {variant, false, disabled, hint, {size, 0}});
        observeWidget(std::string("workbench.") + id);
        return clicked;
    };
    const auto pairedWidth = [&](const char* left, const char* right) {
        const auto half = std::floor((width - spacing) * .5F);
        return half >= std::max(ui::buttonWidth(left), ui::buttonWidth(right)) ? half : -1.F;
    };
    const float levelWidth = pairedWidth("Reset to Level Defaults", "Apply to Level");
    if (button("Reset to Level Defaults", "reset", levelWidth, !service.active()))
        session_->edit("workbench.reset");
    if (levelWidth > 0) ImGui::SameLine();
    if (button("Apply to Level", "apply-to-level", levelWidth, !service.active(), ui::ButtonVariant::Default,
               "Copy the preview to the level. Use Save to write the level file."))
        session_->edit("workbench.apply-to-level");

    ImGui::SeparatorText("Draft Presets");
    if (!service.hasStorage(context)) {
        ui::statusText("Save the document before managing drafts.", ui::StatusKind::Neutral);
        ImGui::EndDisabled();
        return;
    }
    std::vector<std::string> drafts;
    std::string error;
    try {
        drafts = service.draftNames(context);
    } catch (const std::exception& e) {
        error = e.what();
    }
    const auto& name = service.draftName();
    const auto existing = std::find(drafts.begin(), drafts.end(), name) != drafts.end();
    const float reloadWidth = ui::buttonWidth("Reload");
    ImGui::SetNextItemWidth(std::max(1.F, width - reloadWidth - spacing));
    if (ImGui::BeginCombo("##drafts", existing ? name.c_str() : (drafts.empty() ? "No saved drafts" : "Choose draft"))) {
        for (std::size_t i = 0; i < drafts.size(); ++i) {
            if (ImGui::Selectable(drafts[i].c_str(), drafts[i] == name) && drafts[i] != name)
                session_->edit("workbench.draft.name", {{"name", drafts[i]}});
            observeWidget("workbench.draft." + std::to_string(i));
        }
        ImGui::EndCombo();
    }
    observeWidget("workbench.drafts");
    ImGui::SameLine();
    if (button("Reload", "reload", reloadWidth, false)) session_->edit("workbench.draft.reload");
    if (!error.empty()) ui::statusText(error.c_str(), ui::StatusKind::Error);
    std::array<char, WorkbenchPresetService::maxNameBytes + 1> buffer{};
    std::copy(name.begin(), name.end(), buffer.begin());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##name", "Draft name", buffer.data(), buffer.size()))
        session_->edit("workbench.draft.name", {{"name", buffer.data()}}, "workbench.name");
    observeWidget("workbench.name");
    endDrag();
    const auto* saveLabel = existing ? "Update Draft" : "Save Draft";
    const float draftWidth = pairedWidth(saveLabel, "Apply Preset");
    if (button(saveLabel, "save", draftWidth, !error.empty() || name.empty(), ui::ButtonVariant::Primary))
        session_->edit("workbench.draft.save", {{"name", name}, {"replace", existing}});
    if (draftWidth > 0) ImGui::SameLine();
    if (button("Apply Preset", "apply", draftWidth, !existing))
        session_->edit("workbench.draft.apply", {{"name", name}});
    if (button("Delete Draft", "delete", -1.F, !existing))
        session_->edit("workbench.draft.delete", {{"name", name}});
    ImGui::EndDisabled();
}
}  // namespace azurerender
#endif
