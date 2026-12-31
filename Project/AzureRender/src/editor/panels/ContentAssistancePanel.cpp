#include "ui/localization/Localization.hpp"
#include "editor/panels/CorePanels.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/AdvancedInfo.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
namespace azurerender {
void ImGuiEditorLayer::drawContentAssistancePanel(PanelContext& panel){
    if(!ImGui::Begin(ui::tr("内容辅助###assistance"),workspace_.open("assistance"))){ImGui::End();return;}
    if(!session_->modelAvailable()){
        ImGui::TextWrapped(ui::tr("Content assistance requires an enabled model service. Materials, textures and physics remain available through their authoring controls."));observeWidget("assistance.unavailable");
        if (ui::button(ui::tr("配置内容辅助…"))) {
            workspace_.showSettings(EditorSettingsPage::Content);
            ImGui::SetWindowFocus(ui::tr("设置###settings"));
        }
        observeWidget("assistance.configure");
        ImGui::End();
        return;
    }
    const auto description=session_->edit("ai.describe");
    if(!description){ImGui::TextWrapped("%s",session_->lastError().c_str());ImGui::End();return;}
    const auto report=session_->proposalReport();const auto state=report.at("state").get<std::string>();
    ImGui::Text(ui::tr("Proposal: %s"),state.c_str());
    if(ImGui::BeginCombo(ui::tr("Domain"),proposalDomain_.c_str())){
        for(const auto& domain:description.value.at("domains")){const auto id=domain.at("id").get<std::string>();if(ImGui::Selectable(id.c_str(),id==proposalDomain_)){proposalDomain_=id;proposalTarget_="document";}observeWidget("ai.domain."+id);}ImGui::EndCombo();
    }observeWidget("ai.domain");
    std::string targetName = ui::tr("当前文档");
    if (proposalTarget_ != "document") {
        targetName = ui::tr("缺失引用");
        if (proposalDomain_ == "physics" || proposalDomain_ == "scene") {
            for (const auto& item : panel.view().scene().nodes)
                if (item.id == proposalTarget_) targetName = item.name;
        } else if (panel.view().isProject()) {
            const auto& records = panel.view().assets().records();
            const auto it = records.find(proposalTarget_);
            if (it != records.end()) targetName = it->second.virtualPath;
        }
    }
    ImGui::TextWrapped("%s  %s", ui::tr("应用目标"), targetName.c_str());
    observeWidget("ai.target");
    if (proposalTarget_ != "document") {
        const auto observe = [this](const auto& id) { observeWidget(id); };
        ui::advancedInfo("ai.advanced", observe, [&] {
            ui::readOnlyInfo(ui::tr("目标标识"), proposalTarget_, "ai.copy-id", observe,
                [this](const auto& id) { notifications_.copyId(id); });
        });
        if (ui::button(ui::tr("使用当前文档"))) proposalTarget_ = "document";
        observeWidget("ai.use-document");
    }
    if(proposalDomain_=="physics"||proposalDomain_=="scene"){
        if (const auto* node = panel.view().selectedNode()) {
            if (ui::button(ui::tr("Use selected object"))) proposalTarget_ = node->id;
            observeWidget("ai.use-node");
        }
    }else if(proposalDomain_=="material"||proposalDomain_=="texture"){
        ui::ButtonOptions pick;pick.disabled=assetPanel_->presentation.selectedAssets_.size()!=1;
        if (pick.disabled) pick.tooltip = ui::tr("请只选择一个资源。");
        if(ui::button(ui::tr("Use selected asset"),pick))proposalTarget_=*assetPanel_->presentation.selectedAssets_.begin();observeWidget("ai.use-asset");
    }
    ImGui::SetNextItemWidth(-1);ImGui::InputText(ui::tr("Instruction"),proposalInstruction_.data(),proposalInstruction_.size());observeWidget("ai.instruction");
    ui::ButtonOptions generate;generate.disabled=state=="Generating"||session_->playing()||session_->building()||proposalInstruction_[0]=='\0';
    if (generate.disabled) generate.tooltip = ui::tr(state == "Generating" ? "生成正在进行中。" :
        proposalInstruction_[0] == 0 ? "请先填写生成指令。" : "请先停止预览或等待发布结束。");
    if(ui::button(ui::tr("Generate"),generate))session_->edit("ai.generate",{{"runId","editor-ai-"+std::to_string(++proposalSequence_)},{"domain",proposalDomain_},{"target",proposalTarget_},{"instruction",proposalInstruction_.data()}});observeWidget("ai.generate");
    ImGui::SameLine();ui::ButtonOptions active;active.disabled=state!="Generating";
    if (active.disabled) active.tooltip = ui::tr("当前没有生成任务。");
    if(ui::button(ui::tr("Cancel"),active))session_->edit("ai.cancel");observeWidget("ai.cancel");
    ImGui::SameLine();ui::ButtonOptions ready;ready.disabled=state!="Ready";
    if (ready.disabled) ready.tooltip = ui::tr("请先生成可用提案。");
    if(ui::button(ui::tr("Reject"),ready))session_->edit("ai.reject");observeWidget("ai.reject");
    ImGui::SameLine();ready.disabled=ready.disabled||session_->playing()||session_->building();
    if(ui::button(ui::tr("Apply"),ready))session_->edit("ai.apply");observeWidget("ai.apply");
    if(ImGui::CollapsingHeader(ui::tr("Proposal difference")))ImGui::TextWrapped("%s",report.value("diff",nlohmann::json::array()).dump(2).c_str());
    if(report.contains("diagnostics"))for(const auto& diagnostic:report.at("diagnostics"))ImGui::TextWrapped("%s",diagnostic.dump().c_str());
    ImGui::End();
}
}
#endif
