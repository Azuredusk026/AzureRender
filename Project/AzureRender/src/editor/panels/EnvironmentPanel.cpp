#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"
#include "ui/Widgets.hpp"
#ifdef AZURERENDER_HAS_IMGUI
namespace azurerender {
void ImGuiEditorLayer::drawEnvironmentPanel(PanelContext& context) {
    if(!ImGui::Begin(ui::tr("环境###environment"),workspace_.open("environment"))){ImGui::End();return;}
    const auto& view=context.view();
    ImGui::TextUnformatted(ui::tr("Scene rendering and presentation"));
    ImGui::BeginDisabled(session_->playing()||session_->building());
    const RenderSettings& settings = view.renderSettings();
    int renderer=settings.sceneType==SceneType::PathTracing?1:0;
    if(ui::combo(ui::tr("渲染模式###renderer"),&renderer,"实时渲染\0路径追踪\0"))
        session_->edit("render.settings",{{"values",{{"renderer",renderer?"pathtracing":"character"}}}},"renderer");
    if(renderer){
        ImGui::Text(ui::tr("已累积 %u / %u 个采样"),renderSamples_,renderTargetSamples_);
        bool denoise=settings.pathTraceDenoise;
        if(ImGui::Checkbox(ui::tr("预览降噪###pt-denoise"),&denoise))session_->edit("render.settings",{{"values",{{"pathTraceDenoise",denoise}}}},"pt-denoise");
        int samples=static_cast<int>(settings.pathTraceSamples),bounces=static_cast<int>(settings.pathTraceBounces);
        if(ImGui::SliderInt(ui::tr("目标采样数###pt-samples"),&samples,1,4096))session_->edit("render.settings",{{"values",{{"pathTraceSamples",samples}}}},"pt-samples");
        if(ImGui::SliderInt(ui::tr("散射次数###pt-bounces"),&bounces,1,16))session_->edit("render.settings",{{"values",{{"pathTraceBounces",bounces}}}},"pt-bounces");
        ImGui::TextWrapped("%s",ui::tr("静止时累积采样，移动相机或修改场景后重新开始。"));
    }
    int skyMode=static_cast<int>(settings.sky.mode);
    if(ui::combo(ui::tr("天空背景###sky-mode"),&skyMode,"程序天空\0环境贴图\0纯色\0"))
        session_->edit("render.settings",{{"values",{{"skyMode",skyMode}}}},"sky-mode");
    if(settings.sky.mode==SkyMode::Solid){
        auto color=settings.sky.color;
        if(ImGui::ColorEdit3(ui::tr("背景颜色###sky-color"),color.data()))
            session_->edit("render.settings",{{"values",{{"skyColor",color}}}},"sky-color");
    }
    float intensity=settings.sky.intensity;
    const auto& intensityField = renderEnvironmentProperty("skyIntensity");
    if(ImGui::SliderFloat(ui::tr("天空亮度###sky-intensity"),&intensity,
                          static_cast<float>(intensityField.minimum),static_cast<float>(intensityField.maximum)))
        session_->edit("render.settings",{{"values",{{"skyIntensity",intensity}}}},"sky-intensity");
    if(settings.sky.mode!=SkyMode::Solid){
        float rotation=settings.sky.rotationDegrees;
        const auto& rotationField = renderEnvironmentProperty("skyRotation");
        if(ImGui::SliderFloat(ui::tr("天空朝向###sky-rotation"),&rotation,
                              static_cast<float>(rotationField.minimum),static_cast<float>(rotationField.maximum),"%.0f"))
            session_->edit("render.settings",{{"values",{{"skyRotation",rotation}}}},"sky-rotation");
    }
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
    ImGui::EndDisabled();ImGui::End();
}
}
#endif
