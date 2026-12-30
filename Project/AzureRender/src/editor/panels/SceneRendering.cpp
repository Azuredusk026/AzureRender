#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"
#include "ui/Widgets.hpp"
#ifdef AZURERENDER_HAS_IMGUI
namespace azurerender {
void ImGuiEditorLayer::drawSceneRendering(PanelContext& context) {
    const auto& view = context.view();
    ImGui::BeginDisabled(session_->playing() || session_->building());
    const auto settings = view.renderSettings();
    ImGui::SeparatorText(ui::tr("渲染管线"));
    const auto activeId = settings.pipeline ? settings.pipeline->pipelineId : std::string(sceneTypeName(settings.sceneType));
    const auto defaults = std::find_if(pipelines_.begin(), pipelines_.end(),
        [&](const auto& option) { return option.pipelineId == activeId; });
    auto selection = settings.pipeline.value_or(defaults == pipelines_.end()
        ? RenderPipelineSelection{activeId, {}} : *defaults);
    const auto select = [&](const RenderPipelineSelection& option) {
        session_->edit("render.settings", {{"values", {{"pipelineId", option.pipelineId}, {"featureIds", option.featureIds}}}}, "pipeline");
    };
    if (ImGui::BeginCombo(ui::tr("渲染管线###renderer"), activeId.c_str())) {
        for (const auto& option : pipelines_)
            if (ImGui::Selectable(option.pipelineId.c_str(), option.pipelineId == activeId)) select(option);
        ImGui::EndCombo();
    }
    if (ImGui::CollapsingHeader(ui::tr("管线特性"))) for (const auto& id : features_) {
        auto it = std::find(selection.featureIds.begin(), selection.featureIds.end(), id);
        bool enabled = it != selection.featureIds.end();
        if (ImGui::Checkbox(id.c_str(), &enabled)) {
            if (enabled) selection.featureIds.push_back(id);
            else selection.featureIds.erase(it);
            select(selection);
        }
    }
    if (activeId == "pathtracing") {
        ImGui::Text(ui::tr("已累积 %u / %u 个采样"),renderSamples_,renderTargetSamples_);
        bool denoise=settings.pathTraceDenoise;
        if(ImGui::Checkbox(ui::tr("预览降噪###pt-denoise"),&denoise))session_->edit("render.settings",{{"values",{{"pathTraceDenoise",denoise}}}},"pt-denoise");
        int samples=static_cast<int>(settings.pathTraceSamples),bounces=static_cast<int>(settings.pathTraceBounces);
        if(ImGui::SliderInt(ui::tr("目标采样数###pt-samples"),&samples,1,4096))session_->edit("render.settings",{{"values",{{"pathTraceSamples",samples}}}},"pt-samples");
        if(ImGui::SliderInt(ui::tr("散射次数###pt-bounces"),&bounces,1,16))session_->edit("render.settings",{{"values",{{"pathTraceBounces",bounces}}}},"pt-bounces");
        ImGui::TextWrapped("%s",ui::tr("静止时累积采样，移动相机或修改场景后重新开始。"));
    }
    ImGui::SeparatorText(ui::tr("图像质量"));
    float outline = settings.outline.strength;
    if (ImGui::SliderFloat(ui::tr("Outline"), &outline, 0.0F, 2.0F)) {
        session_->edit("render.settings",{{"values",{{"outline",outline}}}},"render-outline");
    }
    float shadowRadius = settings.shadow.maximumFilterRadiusTexels;
    if (ImGui::SliderFloat(
            ui::tr("Shadow Softness"), &shadowRadius, 1.0F, 16.0F, "%.1f texels")) {
        session_->edit("render.settings",{{"values",{{"shadowRadius",shadowRadius}}}},"render-shadowRadius");
    }
    int aa=static_cast<int>(settings.antiAliasing);
    if(ui::combo(ui::tr("Anti-aliasing"),&aa,"Off\0Edge adaptive\0Supersampling 2x\0Temporal\0Multisampling 4x\0"))
        session_->edit("render.settings",{{"values",{{"antiAliasing",aa}}}},"render-aa");
    float exposure = settings.grade.exposureEv;
    const auto& exposureField = renderEnvironmentProperty("exposure");
    if (ImGui::SliderFloat(ui::tr("Exposure EV"), &exposure,
                           static_cast<float>(exposureField.minimum),static_cast<float>(exposureField.maximum))) {
        session_->edit("render.settings",{{"values",{{"exposure",exposure}}}},"render-exposure");
    }
    ImGui::EndDisabled();
}

} // namespace azurerender
#endif
