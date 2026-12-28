#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include "editor/panels/LayeredPreviewControls.hpp"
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
    const auto slider = [&](const char* key, const char* label, float value, const char* format,
                            ImGuiSliderFlags flags = 0) {
        const auto& property = WorkbenchPresetService::valueSchema().at("properties").at(key);
        row(label);
        const auto id = std::string("workbench.field.") + key;
        ImGui::PushID(key);
        if (ImGui::SliderFloat("##value", &value, property.at("minimum").get<float>(),
                               property.at("maximum").get<float>(), format, ImGuiSliderFlags_AlwaysClamp | flags))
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
    const auto& study = session_->study();
    const bool studyView = study.active() && settings.pipeline && settings.pipeline->pipelineId == "character.npr";
    const bool external = session_->viewportDiagnosticMode().has_value() || service.postView() != "output";
    const auto studySlider = [&](const char* key, const char* label, float value, bool available, const char* reason) {
        const bool disabled = studyView && (external || !available);
        ImGui::BeginDisabled(disabled);
        slider(key, ui::tr(label), value, "%.2f");
        ImGui::EndDisabled();
        if (disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", ui::tr(external ? "Reset the external diagnostic or select a render stage first." : reason));
    };
    studySlider("localLightStrength", "Local Lighting", settings.localLightStrength, study.showsLocalLighting(),
                "Local lighting only affects Shaded Output and Pass 2: Local Lighting.");
    studySlider("outline", "Outline", settings.outline.strength, study.usesCreaseStrength(),
                "Enable inner creases in a shaded view to adjust their strength. The mask uses full strength.");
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
    const bool showPost = ImGui::CollapsingHeader("Post Processing");
    observeWidget("workbench.post");
    if (showPost) {
        const auto toggle = [&](const char* key, const char* label, bool value) {
            if (ImGui::Checkbox(label, &value)) change({{key, value}});
            observeWidget(std::string("workbench.field.") + key);
        };
        const auto channels = [&](const char* key, const char* label, auto value, const char* format) {
            const auto& limits = WorkbenchPresetService::valueSchema().at("properties").at(key).at("items");
            const auto low = limits.at("minimum").get<float>(), high = limits.at("maximum").get<float>();
            const auto id = std::string("workbench.field.") + key;
            row(label);
            ImGui::PushID(key);
            if (ImGui::SliderScalarN("##channels", ImGuiDataType_Float, value.data(), static_cast<int>(value.size()),
                                     &low, &high, format, ImGuiSliderFlags_AlwaysClamp))
                change({{key, value}}, id);
            observeWidget(id);
            endDrag();
            ImGui::PopID();
        };
        toggle("bloomEnabled", "Bloom", settings.bloom.enabled);
        ImGui::BeginDisabled(!settings.bloom.enabled);
        slider("bloomThreshold", "Threshold", settings.bloom.threshold, "%.2f");
        slider("bloomSoftKnee", "Soft Knee", settings.bloom.softKnee, "%.2f");
        slider("bloomScatter", "Scatter", settings.bloom.scatter.value_or(.6F), "%.2f");
        slider("bloomStrength", "Strength", settings.bloom.strength, "%.2f");
        ImGui::EndDisabled();
        toggle("toneMapping", "Tone Mapping", settings.grade.toneMappingEnabled);
        ImGui::BeginDisabled(!settings.grade.toneMappingEnabled);
        row("Curve");
        const bool neutral = settings.grade.toneCurve == ToneCurve::Neutral;
        if (ImGui::BeginCombo("##toneCurve", neutral ? "Neutral" : "ACES")) {
            if (ImGui::Selectable("ACES", !neutral) && neutral) change({{"toneCurve", "aces"}});
            observeWidget("workbench.toneCurve.aces");
            if (ImGui::Selectable("Neutral", neutral) && !neutral) change({{"toneCurve", "neutral"}});
            observeWidget("workbench.toneCurve.neutral");
            ImGui::EndCombo();
        }
        observeWidget("workbench.field.toneCurve");
        ImGui::EndDisabled();
        channels("whiteBalance", "Temp / Tint", settings.grade.whiteBalance, "%+.0f");
        channels("gradeLift", "Lift RGB", settings.grade.lift, "%+.2f");
        channels("gradeGamma", "Gamma RGB", settings.grade.gamma, "%.2f");
        channels("tint", "Gain RGB", settings.grade.tint, "%.2f");
        slider("saturation", "Saturation", settings.grade.saturation, "%.2f");
        slider("contrast", "Contrast", settings.grade.contrast, "%.2f");
        slider("lutContribution", "LUT Mix", settings.grade.lutContribution, "%.2f");
        if (settings.grade.lut.asset.empty()) ImGui::TextDisabled("No LUT assigned in this level");
        slider("vignetteStrength", "Vignette", settings.grade.vignetteStrength, "%.2f");
        slider("vignetteInner", "Inner Radius", settings.grade.vignetteInner, "%.2f");
        slider("vignetteOuter", "Outer Radius", settings.grade.vignetteOuter, "%.2f");
        channels("lensDispersion", "Fringe G / B", settings.grade.lensDispersion, "%+.3f");
        ImGui::SeparatorText("Screen Lens");
        toggle("lensWeatherFirst", "Weather First", settings.lens.weatherFirst);
        slider("lensRain", "Raindrops", settings.lens.rain, "%.2f");
        slider("lensRipple", "Ripple", settings.lens.ripple, "%.2f");
        slider("lensRadius", "Defocus (px)", settings.lens.radius, "%.2f");
        slider("lensFocus", "Focus (m)", settings.lens.focus, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("lensRange", "Range (m)", settings.lens.range, "%.2f", ImGuiSliderFlags_Logarithmic);
    }
    const bool showLayers = ImGui::CollapsingHeader("2D Layers");
    observeWidget("workbench.layers");
    if (showLayers) {
        constexpr std::array<const char*, 7> views{
            "Composite", "Before Weather", "Albedo", "Normals", "Mask", "Depth", "Off"};
        choice("layeredView", "Layer View", settings.layered.view, views);
        slider("layeredLight", "2D Lighting", settings.layered.light, "%.2fx");
        slider("layeredWeather", "Weather", settings.layered.weather, "%.2fx");
        slider("layeredBlur", "Defocus", settings.layered.blur, "%.2fx");
    }
    const auto& sequence = service.sequence();
    if (!sequence.error().empty()) ImGui::TextWrapped("Sequence: %s", sequence.error().c_str());
    if (!sequence.nodes().empty()) {
        const bool showSequence = ImGui::CollapsingHeader("Sequence Preview", ImGuiTreeNodeFlags_DefaultOpen);
        observeWidget("workbench.sequence");
        if (showSequence) {
            const auto& selected = sequence.cursor();
            const auto seek = [&](const std::string& id, double seconds, const std::string& merge = {}) {
                session_->edit("workbench.sequence.seek", {{"node", id}, {"seconds", seconds}}, merge);
            };
            row("Node");
            if (ImGui::BeginCombo("##sequenceNode", selected.id.empty() ? "Level pose" : selected.id.c_str())) {
                if (ImGui::Selectable("Level pose", selected.id.empty()) && !selected.id.empty()) seek("", 0);
                observeWidget("workbench.sequence.clear");
                unsigned index = 0;
                for (const auto& node : sequence.nodes()) {
                    ImGui::PushID(static_cast<int>(index));
                    if (ImGui::Selectable(node.id.c_str(), node.id == selected.id)) seek(node.id, 0);
                    observeWidget("workbench.sequence.node." + std::to_string(index++));
                    if (node.id == selected.id) ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            observeWidget("workbench.sequence.node");
            const auto& nodes = sequence.nodes();
            const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.id == selected.id; });
            if (it != nodes.end()) {
                float seconds = static_cast<float>(selected.seconds);
                row("Time");
                if (ImGui::SliderFloat("##sequenceTime", &seconds, 0.F, static_cast<float>(std::max(.1, it->duration)),
                                       "%.2f s", ImGuiSliderFlags_AlwaysClamp))
                    seek(it->id, seconds, "workbench.sequence.time");
                observeWidget("workbench.sequence.time");
                endDrag();
                drawLayeredPreviewControls(*session_, [this](const std::string& id) { observeWidget("workbench." + id); });
            }
        }
    }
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
    if (button("Reset to Level Defaults", "reset", levelWidth, !service.active() && service.postView() == "output"))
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
