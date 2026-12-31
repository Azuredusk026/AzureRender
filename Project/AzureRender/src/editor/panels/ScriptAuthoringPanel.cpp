#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/AdvancedInfo.hpp"
#include "editor/shell/AssetPathField.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
namespace azurerender {
void ImGuiEditorLayer::drawScriptAuthoringPanel(PanelContext& panel){
    if(!ImGui::Begin(ui::tr("脚本制作###scripts"),workspace_.open("scripts"))){ImGui::End();return;}
    if(!panel.view().isProject()){ImGui::TextUnformatted(ui::tr("打开项目后可创建与附加脚本。"));ImGui::End();return;}
    const auto& projectFile=panel.view().project().file;
    if (scriptProject_ != projectFile) {
        scriptProject_ = projectFile;
        scriptCreation_.reset();
        scriptFolder_ = studio::initialFolder(panel.view().project());
        scriptTemplateBackend_ = "lua";
        scriptName_ = "NewBehaviour.lua";
    }
    ui::sectionHeading(ui::tr("脚本制作"),ui::tr("创建脚本、定位资源，并将逻辑附加到选中物体。"));
    const auto createTemplate=[&] {
        auto result=session_->edit("script.template",{{"backend",scriptTemplateBackend_},{"path",scriptFolder_ + scriptName_}});
        if(result)scriptCreation_=ScriptCreationReceipt{projectFile,
            result.value.at("asset").get<std::string>(),result.value.at("path").get<std::string>()};
        return result;
    };
    const bool locked = session_->playing() || session_->building();
    const auto* lockReason = ui::tr("请先停止预览或等待构建完成。");
    const auto backends = session_->scriptAuthoring().describe();
    const auto backendName = [](const nlohmann::json& backend) {
        const auto& name = backend.at("label").get_ref<const std::string&>();
        return backend.at("extension") == ".cs" ? "C# (" + name + ")" : name;
    };
    const auto current = std::find_if(backends.begin(), backends.end(), [&](const auto& backend) {
        return backend.at("id") == scriptTemplateBackend_;
    });
    const auto preview = current == backends.end() ? scriptTemplateBackend_ : backendName(*current);
    ImGui::BeginDisabled(locked);
    if(ImGui::BeginCombo(ui::tr("脚本语言"),preview.c_str())){
        for(const auto& backend:backends){
            const auto id=backend.at("id").get<std::string>();
            if (ImGui::Selectable(backendName(backend).c_str(), id == scriptTemplateBackend_) && id != scriptTemplateBackend_) {
                scriptTemplateBackend_ = id;
                scriptName_ = "NewBehaviour" + backend.at("extension").get<std::string>();
            }
            observeWidget("script.backend."+id);
        }ImGui::EndCombo();
    }observeWidget("script.backend");
    ui::disabledHint(locked, lockReason);
    const auto observe = [this](const auto& id) { observeWidget(id); };
    const auto extension = current == backends.end() ? std::string() : current->at("extension").get<std::string>();
    studio::folderField(*session_, notifications_, scriptFolder_, "script", observe, "script.template-path");
    ImGui::TextDisabled("%s", ui::tr("请在项目资源目录中创建脚本。"));
    observeWidget("script.template-path-label");
    const bool valid = studio::nameField(scriptName_, extension, "script", observe, "script.name") &&
                       !scriptFolder_.empty() && !extension.empty();
    const auto* invalid = ui::tr("请检查资源目录和文件名。");
    if (ui::button(ui::tr("创建脚本"), {ui::ButtonVariant::Default, false, !valid})) static_cast<void>(createTemplate());
    observeWidget("script.create");
    ui::disabledHint(locked || !valid, locked ? lockReason : invalid);
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("重新加载脚本")));
    if(ui::button(ui::tr("重新加载脚本")))session_->edit("script.reload",{{"backend",scriptTemplateBackend_}});
    observeWidget("script.reload");
    ui::disabledHint(locked, lockReason);
    if(scriptCreation_){
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("定位资源")));
        if(ui::button(ui::tr("定位资源")))session_->edit("script.reveal",{{"asset",scriptCreation_->asset}});
        observeWidget("script.locate-created");
        ui::disabledHint(locked, lockReason);
        ImGui::SameLine();
        ImGui::TextWrapped(ui::tr("已创建脚本：%s"),scriptCreation_->path.c_str());
    }
    const auto* owner=panel.view().selectedNode();
    const char* reason = nullptr;
    if (locked) reason = lockReason;
    else if (!valid) reason = invalid;
    else if (current != backends.end() && current->at("extension") == ".cs")
        reason = ui::tr("请先创建 C# 源文件，通过托管构建生成 .azscript，再从属性面板附加。");
    else if (scriptTemplateBackend_ != "lua")
        reason = ui::tr("此脚本后端需要先构建脚本资源，再从属性面板附加。");
    else if (!owner) reason = ui::tr("先在层级或场景中选择一个物体。");
    else if (!panel.view().componentData(owner->id, "azure.script").is_null())
        reason = ui::tr("目标已有脚本，请在脚本组件中更换引用。");
    ImGui::BeginDisabled(reason != nullptr);
    if(ui::button(ui::tr("创建并附加到选中物体"))){
        const auto node=owner->id;
        const auto result=createTemplate();
        if(result)session_->edit("script.attach",{{"node",node},{"asset",result.value.at("asset")}});
    }
    observeWidget("script.create-attach");
    if (ui::disabledHint(reason != nullptr, reason)) observeWidget("hint.script.attach");
    ImGui::EndDisabled();
    if(const auto* attachment=panel.view().selectedNode())ImGui::TextWrapped(ui::tr("附加目标：%s"),attachment->name.c_str());
    else ImGui::TextUnformatted(ui::tr("先在层级或场景中选择一个物体。"));
    ImGui::EndDisabled();
    if(const auto* selected=panel.view().selectedNode()){
        for(const auto* type:{"azure.script","azure.managed-script"}){
            const auto component=panel.view().componentData(selected->id,type);
            if(component.is_null())continue;
            const auto asset=component.value("asset",std::string());
            if(asset.empty())continue;
            ImGui::PushID(type);
            const auto& records = panel.view().assets().records();
            const auto record = records.find(asset);
            ImGui::TextWrapped("%s", record == records.end() ? ui::tr("缺失引用") : record->second.virtualPath.c_str());
            ui::advancedInfo(std::string("script.advanced.") + type, observe, [&] {
                ui::readOnlyInfo(ui::tr("资源标识"), asset, std::string("script.copy-id.") + type, observe,
                                 [this](const auto& value) { notifications_.copyId(value); });
            });
            if(ui::button(ui::tr("定位资源")))session_->edit("script.reveal",{{"asset",asset}});observeWidget(std::string("script.reveal.")+type);ImGui::PopID();
        }
    }
    ImGui::TextWrapped(ui::tr("Lua 脚本可以直接附加。C# 源文件需经托管构建流程生成 .azscript 后附加。"));
    ImGui::End();
}
}
#endif
