#include "editor/ImGuiEditorLayer.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "foundation/Environment.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace azurerender {
void ImGuiEditorLayer::updateStudyWorkspace(bool initial) {
    const bool enabled=session_->study().enabled();
    if(!initial && studyWorkspace_==enabled) return;
    if(!initial) {
        ImGui::SaveIniSettingsToDisk(iniPath_.c_str());
        workspace_.save(layoutDirectory_);
        ImGui::ClearIniSettings();
        dockingLayoutInitialized_=false;
    }
    studyWorkspace_=enabled;
    workspace_.setProjectDetail("npr-study", enabled);
    layoutDirectory_=enabled?configDirectory_/"npr-study":configDirectory_;
    std::filesystem::create_directories(layoutDirectory_);
    const bool restored=workspace_.load(layoutDirectory_);
    if(!restored) workspace_.resetForProject();
    for(const auto& [category,policy]:workspace_.overlayPolicies)
        if(session_->viewportOverlays().contains(category)) session_->viewportOverlayPolicies()[category]=policy;
    iniPath_=(layoutDirectory_/"layout.ini").u8string();
    if(restored && std::filesystem::exists(layoutDirectory_/"layout.ini")) {
        std::ifstream file(layoutDirectory_/"layout.ini");
        std::string contents((std::istreambuf_iterator<char>(file)),{});
        if(contents.find("[Docking][Data]")!=std::string::npos)
            ImGui::LoadIniSettingsFromMemory(contents.c_str());
        else {
            workspace_.diagnostic="Invalid docking data. Default layout loaded.";
            workspace_.resetForProject();
        }
    } else if(!initial) workspaceRebuildRequested_=true;
    if (!restored && initial)
        if (const auto preset = environmentPath("AZURERENDER_EDITOR_WORKSPACE"))
            session_->edit("workspace.preset", {{"id", preset->u8string()}});
    if(!workspace_.diagnostic.empty()) session_->log(workspace_.diagnostic);
}

void ImGuiEditorLayer::drawNprStudyPanel(PanelContext& context) {
    if(!ImGui::Begin("NPR Study###npr-study",workspace_.open("npr-study"))) {ImGui::End();return;}
    const auto& study=session_->study();
    if(!study.enabled()) {
        ImGui::TextWrapped("Open a project with an npr-study.json scene list.");
        ImGui::End();
        return;
    }
    if(session_->playing()) {
        ImGui::TextWrapped("Stop game preview to use the study controls.");
        ImGui::End();
        return;
    }
    const bool compact=ImGui::GetContentRegionAvail().y < ImGui::GetFrameHeight()*17.F;
    if(compact) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(6*dpi_,2*dpi_));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6*dpi_,3*dpi_));
    }
    const auto preview=[&](const nlohmann::json& args){session_->edit("npr.preview",args);};
    ImGui::SeparatorText("Scene");
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##study-scene",study.active()?study.current().label.c_str():"Choose scene")) {
        for(unsigned i=0;i<study.scenes().size();++i) {
            const auto& scene=study.scenes()[i];
            ImGui::PushID(static_cast<int>(i));
            if(ImGui::Selectable(scene.label.c_str(),i==study.index()) && i!=study.index())
                session_->edit("document.open",{{"path",scene.file}});
            observeWidget("npr.scene."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observeWidget("npr.scenes");
    if(!study.active()) {if(compact) ImGui::PopStyleVar(2);ImGui::End();return;}
    const auto& settings=context.view().renderSettings();
    if(!settings.pipeline || settings.pipeline->pipelineId!="character.npr") {
        if(compact) ImGui::PopStyleVar(2);
        ImGui::TextWrapped("This scene needs the character.npr pipeline.");
        ImGui::End();
        return;
    }

    const float spacing=ImGui::GetStyle().ItemSpacing.x;
    auto pairedButton=[&](const char* label,float width,bool selected=false) {
        return ui::button(label,{ui::ButtonVariant::Default,selected,false,{},ImVec2(width,0)});
    };
    const auto half=std::floor((ImGui::GetContentRegionAvail().x-spacing)*.5F);
    if(pairedButton(study.frozen()?"Play idle":"Freeze",half))
        preview({{"frozen",!study.frozen()}});
    observeWidget("npr.freeze");
    ImGui::SameLine();
    if(pairedButton("Reset shot",half)) preview({{"home",true}});
    observeWidget("npr.reset");
    if(study.frozen()) {
        float seconds=static_cast<float>(study.time());
        ImGui::SetNextItemWidth(-1);
        if(ImGui::SliderFloat("##pose",&seconds,0,static_cast<float>(study.current().seconds)-.001F,
                              "Pose  %.3f s",ImGuiSliderFlags_AlwaysClamp))
            preview({{"time",seconds}});
        observeWidget("npr.time");
    }
    if (!study.posePreset().empty()) {
        const auto& subject = study.current().subject;
        const auto pose = session_->animations().previewPose(subject);
        bool active = pose && pose->id == study.posePreset();
        if (ImGui::Checkbox(study.poseLabel().c_str(), &active)) {
            nlohmann::json args = {{"node", subject}};
            if (active) args["name"] = study.posePreset();
            session_->edit("animation.expression.preview", args);
        }
        observeWidget("npr.pose-preset");
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Vulkan path");
    const auto& overrides = session_->workbenchPresets();
    const auto path = overrides.renderPath();
    if (path) ImGui::TextDisabled("Path controlled by Draft Presets");
    constexpr const char* paths[]={"Traditional multi-pass","Subpasses","Dynamic Rendering Local Read"};
    for(unsigned i=0;i<3;++i) {
        ImGui::BeginDisabled(i==2 && !study.dynamicSupported());
        if (ImGui::RadioButton(paths[i], (path ? static_cast<unsigned>(*path) : study.path()) == i)) {
            if (path) session_->edit("workbench.preview", {{"values", {{"renderPath", i}}}});
            else preview({{"path",i}});
        }
        observeWidget("npr.path."+std::to_string(i));
        ImGui::EndDisabled();
    }
    if(!study.dynamicSupported()) ImGui::TextDisabled("DRLR unavailable on this device");
    ImGui::Spacing();
    ImGui::SeparatorText("View");
    constexpr const char* layers[]={"Final","Material","Normals","Light bands","Depth","Contours"};
    for(unsigned i=0;i<6;++i) {
        if(i%2) ImGui::SameLine();
        if(pairedButton(layers[i],half,study.layer()==i)) preview({{"layer",i}});
        observeWidget("npr.layer."+std::to_string(i));
    }
    bool outline=study.outline();
    if(ImGui::Checkbox("Screen-space outlines",&outline)) preview({{"outline",outline}});
    observeWidget("npr.outline");
    bool clean=study.cleanView();
    if(ImGui::Checkbox("Clean viewport",&clean)) preview({{"clean",clean}});
    observeWidget("npr.clean");

    ImGui::Spacing();
    const bool details=ImGui::CollapsingHeader("Live measurements");
    observeWidget("npr.metrics");
    if(details) {
        const auto data=study.describe();
        ImGui::TextDisabled("%u x %u  /  last %u frames",data["width"].get<unsigned>(),
                            data["height"].get<unsigned>(),study.intervals().frames);
        if(ImGui::BeginTable("Frame statistics",3,ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("ms",ImGuiTableColumnFlags_WidthStretch,1.45F);
            ImGui::TableSetupColumn("Median",ImGuiTableColumnFlags_WidthStretch,1.0F);
            ImGui::TableSetupColumn("P95",ImGuiTableColumnFlags_WidthStretch,1.0F);
            ImGui::TableHeadersRow();
            const auto row=[](const char* label,const NprStudy::Metrics& values) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(label);
                ImGui::TableSetColumnIndex(1);
                if(values.frames) ImGui::Text("%.3f",values.median); else ImGui::TextDisabled("--");
                ImGui::TableSetColumnIndex(2);
                if(values.frames) ImGui::Text("%.3f",values.p95); else ImGui::TextDisabled("--");
            };
            row("GPU frame",study.frameGpu());
            row("GPU local",study.gpu());
            row("CPU rec.",study.cpu());
            row("Editor",study.intervals());
            ImGui::EndTable();
        }
        if(study.switchMs()>0) ImGui::Text("Switch to retired frame  %.1f ms",study.switchMs());
        ImGui::TextWrapped("GPU frame includes shadows, opaque shading, outlines and UI. GPU local and CPU rec. cover main draws and light bands. Editor tracks loop intervals.");
        const auto light = overrides.localLightStrength();
        float strength = light.value_or(study.strength());
        ImGui::SetNextItemWidth(-1);
        if(ImGui::SliderFloat("##fill",&strength,0,1,"Band strength  %.2f",ImGuiSliderFlags_AlwaysClamp)) {
            if (light) session_->edit("workbench.preview", {{"values", {{"localLightStrength", strength}}}},
                                      "workbench.field.localLightStrength");
            else preview({{"strength",strength}});
        }
        if (light && ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        observeWidget("npr.strength");
    }
    if(compact) ImGui::PopStyleVar(2);
    ImGui::End();
}

}  // namespace azurerender
#endif
