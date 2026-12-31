#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include "editor/plugins/EditorPlugins.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace azurerender {
void ImGuiEditorLayer::drawWorkbenchPresetsPanel() {
    using Json = nlohmann::json;
    auto& service = session_->workbenchPresets();
    const auto& context = session_->context();
    const auto settings = service.controls(context);
    const auto& style = ImGui::GetStyle();
    const float width = ImGui::GetContentRegionAvail().x;
    const float spacing = style.ItemSpacing.x;
    const float labelWidth = std::max(ImGui::CalcTextSize(ui::tr("阴影柔和度")).x,
                                      ImGui::CalcTextSize(ui::tr("清晰范围（米）")).x) + spacing * 1.5F;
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
        if (ImGui::BeginCombo("##value", index < labels.size() ? labels[index] : ui::tr("当前不可用"))) {
            for (std::size_t i = 0; i < labels.size(); ++i) {
                const bool disabled = requiresLocalRead &&
                    i == static_cast<std::size_t>(RenderSettings::RenderPath::DynamicRendering) &&
                    !service.dynamicSupported();
                ImGui::BeginDisabled(disabled);
                if (ImGui::Selectable(labels[i], index == i) && i != index) change({{key, i}});
                observeWidget(std::string("workbench.") + key + "." + std::to_string(i));
                if (disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", ui::tr("此设备不支持动态渲染局部读取。"));
                if (i == index) ImGui::SetItemDefaultFocus();
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        observeWidget(std::string("workbench.field.") + key);
        ImGui::PopID();
    };

    ui::statusText(service.active() ? ui::tr("正在使用会话预览") : ui::tr("当前没有工作台覆盖项"),
                   service.active() ? ui::StatusKind::Info : ui::StatusKind::Neutral);
    ImGui::BeginDisabled(session_->playing() || session_->building());
    ImGui::SeparatorText(ui::tr("渲染"));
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
    row(ui::tr("管线"));
    if (ImGui::BeginCombo("##pipeline", pipeline.c_str())) {
        for (const auto& option : pipelines) {
            if (ImGui::Selectable(option.pipelineId.c_str(), option.pipelineId == pipeline)) setPipeline(option);
            observeWidget("workbench.pipeline." + option.pipelineId);
        }
        ImGui::EndCombo();
    }
    observeWidget("workbench.field.pipelineId");
    row(ui::tr("特性"));
    char featureLabel[64];
    std::snprintf(featureLabel, sizeof(featureLabel), ui::tr("%zu 项已启用"), selected.featureIds.size());
    if (ImGui::BeginCombo("##features", featureLabel)) {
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
    const std::array<const char*, 3> paths{ui::tr("传统渲染"), ui::tr("子通道渲染"), ui::tr("局部读取 (DRLR)")};
    const std::array<const char*, 5> sampling{ui::tr("关闭"), ui::tr("边缘自适应"), ui::tr("两倍超采样"), ui::tr("时域抗锯齿"), "MSAA"};
    const std::array<const char*, 3> skies{ui::tr("程序生成"), ui::tr("环境"), ui::tr("纯色")};
    choice("renderPath", ui::tr("渲染路径"), static_cast<unsigned>(settings.renderPath), paths, true);
    choice("antiAliasing", ui::tr("抗锯齿"), settings.antiAliasing, sampling);
    ImGui::SeparatorText(ui::tr("外观"));
    const auto& study = session_->study();
    const bool studyView = study.active() && settings.pipeline && settings.pipeline->pipelineId == "character.npr";
    const bool external = session_->viewportDiagnosticMode().has_value() || service.postView() != "output";
    const auto studySlider = [&](const char* key, const char* label, float value, bool available, const char* reason) {
        const bool disabled = studyView && (external || !available);
        ImGui::BeginDisabled(disabled);
        slider(key, label, value, "%.2f");
        ImGui::EndDisabled();
        if (disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", external ? ui::tr("请先重置外部诊断或选择渲染阶段。") : reason);
    };
    studySlider("localLightStrength", ui::tr("局部补光"), settings.localLightStrength, study.showsLocalLighting(),
                ui::tr("局部补光仅影响着色输出和第 2 遍局部补光视图。"));
    studySlider("outline", ui::tr("描边"), settings.outline.strength, study.usesCreaseStrength(),
                ui::tr("开启着色视图的内部折痕后可调节强度。折痕遮罩固定使用完整强度。"));
    slider("shadowRadius", ui::tr("阴影柔和度"), settings.shadow.maximumFilterRadiusTexels, ui::tr("%.1f 纹素"));
    slider("exposure", ui::tr("曝光"), settings.grade.exposureEv, "%+.2f EV");
    choice("skyMode", ui::tr("天空模式"), static_cast<unsigned>(settings.sky.mode), skies);
    if (settings.sky.mode == SkyMode::Solid) {
        row(ui::tr("天空颜色"));
        auto color = settings.sky.color;
        if (ImGui::ColorEdit3("##skyColor", color.data(), ImGuiColorEditFlags_Float))
            change({{"skyColor", color}}, "workbench.field.skyColor");
        observeWidget("workbench.field.skyColor");
        endDrag();
    }
    slider("skyIntensity", ui::tr("天空强度"), settings.sky.intensity, "%.2f");
    if (settings.sky.mode != SkyMode::Solid)
        slider("skyRotation", ui::tr("天空旋转"), settings.sky.rotationDegrees, ui::tr("%.1f°"));
    const bool showPost = ImGui::CollapsingHeader(ui::tr("后处理###workbench-post"));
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
        toggle("bloomEnabled", ui::tr("泛光"), settings.bloom.enabled);
        ImGui::BeginDisabled(!settings.bloom.enabled);
        slider("bloomThreshold", ui::tr("阈值"), settings.bloom.threshold, "%.2f");
        slider("bloomSoftKnee", ui::tr("软膝"), settings.bloom.softKnee, "%.2f");
        slider("bloomScatter", ui::tr("扩散"), settings.bloom.scatter.value_or(.6F), "%.2f");
        slider("bloomStrength", ui::tr("泛光强度"), settings.bloom.strength, "%.2f");
        ImGui::EndDisabled();
        toggle("toneMapping", ui::tr("色调映射"), settings.grade.toneMappingEnabled);
        ImGui::BeginDisabled(!settings.grade.toneMappingEnabled);
        row(ui::tr("曲线"));
        const bool neutral = settings.grade.toneCurve == ToneCurve::Neutral;
        if (ImGui::BeginCombo("##toneCurve", neutral ? ui::tr("中性") : "ACES")) {
            if (ImGui::Selectable("ACES", !neutral) && neutral) change({{"toneCurve", "aces"}});
            observeWidget("workbench.toneCurve.aces");
            if (ImGui::Selectable(ui::tr("中性"), neutral) && !neutral) change({{"toneCurve", "neutral"}});
            observeWidget("workbench.toneCurve.neutral");
            ImGui::EndCombo();
        }
        observeWidget("workbench.field.toneCurve");
        ImGui::EndDisabled();
        channels("whiteBalance", ui::tr("色温 / 色调"), settings.grade.whiteBalance, "%+.0f");
        channels("gradeLift", ui::tr("暗部 RGB"), settings.grade.lift, "%+.2f");
        channels("gradeGamma", ui::tr("伽马 RGB"), settings.grade.gamma, "%.2f");
        channels("tint", ui::tr("增益 RGB"), settings.grade.tint, "%.2f");
        slider("saturation", ui::tr("饱和度"), settings.grade.saturation, "%.2f");
        slider("contrast", ui::tr("对比度"), settings.grade.contrast, "%.2f");
        slider("lutContribution", ui::tr("LUT 混合"), settings.grade.lutContribution, "%.2f");
        if (settings.grade.lut.asset.empty()) ImGui::TextDisabled(ui::tr("当前关卡尚未指定 LUT"));
        slider("vignetteStrength", ui::tr("暗角"), settings.grade.vignetteStrength, "%.2f");
        slider("vignetteInner", ui::tr("内半径"), settings.grade.vignetteInner, "%.2f");
        slider("vignetteOuter", ui::tr("外半径"), settings.grade.vignetteOuter, "%.2f");
        channels("lensDispersion", ui::tr("色差 G / B"), settings.grade.lensDispersion, "%+.3f");
        ImGui::SeparatorText(ui::tr("镜头效果"));
        toggle("lensWeatherFirst", ui::tr("先处理天气"), settings.lens.weatherFirst);
        slider("lensRain", ui::tr("雨滴"), settings.lens.rain, "%.2f");
        slider("lensRipple", ui::tr("波纹"), settings.lens.ripple, "%.2f");
        slider("lensRadius", ui::tr("散焦（像素）"), settings.lens.radius, "%.2f");
        slider("lensFocus", ui::tr("焦距（米）"), settings.lens.focus, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("lensRange", ui::tr("清晰范围（米）"), settings.lens.range, "%.2f", ImGuiSliderFlags_Logarithmic);
    }
    const bool showLayers = ImGui::CollapsingHeader(ui::tr("二维分层###workbench-layers"));
    observeWidget("workbench.layers");
    if (showLayers) {
        const std::array<const char*, 7> views{
            ui::tr("合成"), ui::tr("天气前"), ui::tr("反照率"), ui::tr("法线图"), ui::tr("遮罩图"), ui::tr("深度"), ui::tr("关闭")};
        choice("layeredView", ui::tr("分层视图"), settings.layered.view, views);
        slider("layeredLight", ui::tr("二维光照"), settings.layered.light, "%.2fx");
        slider("layeredWeather", ui::tr("天气"), settings.layered.weather, "%.2fx");
        slider("layeredBlur", ui::tr("散焦"), settings.layered.blur, "%.2fx");
    }
    const EditorPanelUi panelUi{dpi_, [this](const auto& id) { observeWidget(id); },
        [this](const auto& id, const auto& rect) { observeWidget(id, rect); }};
    for (const auto& provider : session_->plugins().views().workbench.entries()) provider.second(panelUi);
    const auto button = [&](const char* label, const char* id, float size, bool disabled,
                            ui::ButtonVariant variant = ui::ButtonVariant::Default, const char* hint = "") {
        if (disabled) {
            const std::string_view action(id);
            if (action == "save") hint = ui::tr("请填写有效的草稿名称并解决加载错误。");
            else if (action == "reset" || action == "apply-to-level") hint = ui::tr("请先修改预览设置。");
            else hint = ui::tr("请先选择已保存的草稿。");
        }
        const bool clicked = ui::button(label, {variant, false, disabled, hint, {size, 0}});
        observeWidget(std::string("workbench.") + id);
        return clicked;
    };
    const auto pairedWidth = [&](const char* left, const char* right) {
        const auto half = std::floor((width - spacing) * .5F);
        return half >= std::max(ui::buttonWidth(left), ui::buttonWidth(right)) ? half : -1.F;
    };
    const float levelWidth = pairedWidth(ui::tr("恢复关卡默认值"), ui::tr("应用到关卡"));
    if (button(ui::tr("恢复关卡默认值"), "reset", levelWidth, !service.active() && service.postView() == "output"))
        session_->edit("workbench.reset");
    if (levelWidth > 0) ImGui::SameLine();
    if (button(ui::tr("应用到关卡"), "apply-to-level", levelWidth, !service.active(), ui::ButtonVariant::Default,
               ui::tr("将预览复制到关卡，点击“保存”写入关卡文件。")))
        session_->edit("workbench.apply-to-level");

    ImGui::SeparatorText(ui::tr("草稿预设"));
    if (!service.hasStorage(context)) {
        ui::statusText(ui::tr("请先保存文档，再管理草稿。"), ui::StatusKind::Neutral);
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
    const float reloadWidth = ui::buttonWidth(ui::tr("重新加载"));
    ImGui::SetNextItemWidth(std::max(1.F, width - reloadWidth - spacing));
    if (ImGui::BeginCombo("##drafts", existing ? name.c_str() : (drafts.empty() ? ui::tr("暂无已存草稿") : ui::tr("选择草稿")))) {
        for (std::size_t i = 0; i < drafts.size(); ++i) {
            if (ImGui::Selectable(drafts[i].c_str(), drafts[i] == name) && drafts[i] != name)
                session_->edit("workbench.draft.name", {{"name", drafts[i]}});
            observeWidget("workbench.draft." + std::to_string(i));
        }
        ImGui::EndCombo();
    }
    observeWidget("workbench.drafts");
    ImGui::SameLine();
    if (button(ui::tr("重新加载"), "reload", reloadWidth, false)) session_->edit("workbench.draft.reload");
    if (!error.empty()) ui::statusText(error.c_str(), ui::StatusKind::Error);
    std::array<char, WorkbenchPresetService::maxNameBytes + 1> buffer{};
    std::copy(name.begin(), name.end(), buffer.begin());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##name", ui::tr("草稿名称"), buffer.data(), buffer.size()))
        session_->edit("workbench.draft.name", {{"name", buffer.data()}}, "workbench.name");
    observeWidget("workbench.name");
    endDrag();
    const auto* saveLabel = existing ? ui::tr("更新草稿") : ui::tr("保存草稿");
    const float draftWidth = pairedWidth(saveLabel, ui::tr("应用预设"));
    if (button(saveLabel, "save", draftWidth, !error.empty() || name.empty(), ui::ButtonVariant::Primary))
        session_->edit("workbench.draft.save", {{"name", name}, {"replace", existing}});
    if (draftWidth > 0) ImGui::SameLine();
    if (button(ui::tr("应用预设"), "apply", draftWidth, !existing))
        session_->edit("workbench.draft.apply", {{"name", name}});
    if (button(ui::tr("删除草稿"), "delete", -1.F, !existing))
        session_->edit("workbench.draft.delete", {{"name", name}});
    ImGui::EndDisabled();
}
}  // namespace azurerender
#endif
