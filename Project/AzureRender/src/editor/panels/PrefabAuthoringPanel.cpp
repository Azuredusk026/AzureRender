#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/AdvancedInfo.hpp"
#include "editor/shell/AssetPathField.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
namespace azurerender {
void ImGuiEditorLayer::drawPrefabAuthoringPanel(PanelContext& panel){
    if(!ImGui::Begin(ui::tr("预制体制作###prefabs"),workspace_.open("prefabs"))){ImGui::End();return;}
    if(!panel.view().isProject()){ImGui::TextUnformatted(ui::tr("Open a project to author prefabs."));ImGui::End();return;}
    ImGui::BeginDisabled(session_->playing()||session_->building());
    const auto& project = panel.view().project();
    if (prefabProject_ != project.file) {
        prefabProject_ = project.file;
        prefabFolder_ = studio::initialFolder(project);
        prefabName_ = "NewPrefab.azureprefab";
    }
    const auto observe = [this](const auto& id) { observeWidget(id); };
    studio::folderField(*session_, notifications_, prefabFolder_, "prefab", observe, "prefab.output");
    const bool valid = studio::nameField(prefabName_, ".azureprefab", "prefab", observe, "prefab.name");
    const bool selectedNodes = !session_->selection().selected().empty();
    const bool disabled = !selectedNodes || !valid || prefabFolder_.empty();
    ImGui::BeginDisabled(disabled);
    if (ui::button(ui::tr("Create from selection"))) {
        const auto path = prefabFolder_ + prefabName_;
        if (session_->edit("prefab.create", {{"nodes", session_->selection().selected()}, {"path", path}}))
            notifications_.toasts.post("prefab-created", std::string(ui::tr("已创建预制体")) + "  " + prefabName_);
    }
    ui::disabledHint(disabled, ui::tr(!selectedNodes ? "请先选择对象。" : "请检查资源目录和文件名。"));
    observeWidget("prefab.create");
    ImGui::EndDisabled();
    ImGui::Separator();
    const auto instances=panel.view().levelDocument().value("prefabs",nlohmann::json::array());
    const auto document=panel.view().documentId();
    if(document!=prefabDocument_){
        prefabDocument_=document;
        prefabSelectionNode_.clear();
        prefabOverrideInstance_.clear();
    }
    const auto* selected=panel.view().selectedNode();
    const auto selection=selected?selected->id:std::string();
    if(selection!=prefabSelectionNode_){
        prefabSelectionNode_=selection;
        if(selected&&!selected->instanceOf.empty()){
            prefabOverrideInstance_=selection.substr(0,selection.find(':'));
        }
    }
    const auto objectName = [&](const std::string& instance, const std::string& source = {}) {
        const auto prefix = instance + ":";
        for (const auto& item : panel.view().scene().nodes) {
            if (item.id.rfind(prefix, 0) != 0 || (!source.empty() && item.id != prefix + source)) continue;
            if (!item.name.empty() && item.name != item.id) return item.name;
        }
        return std::string(ui::tr("预制体实例"));
    };
    const auto current = prefabOverrideInstance_.empty() ? ui::tr("选择预制体实例") : objectName(prefabOverrideInstance_);
    if (ImGui::BeginCombo(ui::tr("Instance"), current.c_str())) {
        int index = 0;
        for (const auto& instance : instances) {
            const auto id = instance.at("instance").get<std::string>();
            const auto title = objectName(id) + "  (" + std::to_string(++index) + ")";
            ImGui::PushID(id.c_str());
            if (ImGui::Selectable(title.c_str(), id == prefabOverrideInstance_)) prefabOverrideInstance_ = id;
            observeWidget("prefab.instance." + id);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observeWidget("prefab.instance");
    bool present=false;for(const auto& instance:instances)if(instance.at("instance")==prefabOverrideInstance_)present=true;
    if(present){
        ui::advancedInfo("prefab.advanced", observe, [&] {
            ui::readOnlyInfo(ui::tr("实例标识"), prefabOverrideInstance_, "prefab.copy-id", observe,
                             [this](const auto& value) { notifications_.copyId(value); });
        });
        const auto result=session_->edit("prefab.overrides",{{"instance",prefabOverrideInstance_}});
        if(result){const auto& description=result.value;const auto scope=panel.view().documentId()+":"+prefabOverrideInstance_+":"+description.at("baseFingerprint").get<std::string>();
            if(scope!=prefabFieldScope_){prefabSelectedFields_.clear();prefabFieldScope_=scope;}
            const bool changed=description.at("sourceChanged").get<bool>();
            if(changed)ImGui::TextWrapped(ui::tr("Source changed. Save your scene, then reload it to resolve the source version before editing overrides."));
            auto fields=nlohmann::json::array();std::set<std::string> live;
            for(const auto& field:description.at("fields")){
                const auto node=field.at("node").get<std::string>(),path=field.at("path").get<std::string>(),key=node+"\n"+path;live.insert(key);bool selected=prefabSelectedFields_.count(key)>0;
                const auto label = objectName(prefabOverrideInstance_, node) + " · " + (path == "/name" ? ui::tr("名称") : path);ImGui::PushID(key.c_str());
                if(ImGui::Checkbox(label.c_str(),&selected)){if(selected)prefabSelectedFields_.insert(key);else prefabSelectedFields_.erase(key);}observeWidget("prefab.field."+node+path);ImGui::PopID();
                if(selected)fields.push_back({{"node",node},{"path",path}});
            }
            for(auto it=prefabSelectedFields_.begin();it!=prefabSelectedFields_.end();)if(!live.count(*it))it=prefabSelectedFields_.erase(it);else ++it;
            if(description.at("fields").empty())ImGui::TextUnformatted(ui::tr("This instance inherits all source fields."));
            ImGui::TextWrapped(ui::tr("Apply updates the source and every open scene using it. Independent overrides stay in their scenes."));
            const auto* reason = ui::tr(changed ? "源文件已更改，请重新加载。" : "请先选择要处理的字段。");
            ImGui::BeginDisabled(changed||fields.empty());
            if(ui::button(ui::tr("Revert selected fields")))session_->edit("prefab.revert",{{"instance",prefabOverrideInstance_},{"fields",fields}});ui::disabledHint(changed||fields.empty(),reason);observeWidget("prefab.revert");ImGui::SameLine();
            if(ui::button(ui::tr("Apply selected fields to source")))session_->edit("prefab.apply",{{"instance",prefabOverrideInstance_},{"fields",fields},{"baseFingerprint",description.at("baseFingerprint")}});ui::disabledHint(changed||fields.empty(),reason);observeWidget("prefab.apply");ImGui::EndDisabled();
        }
    }else ImGui::TextUnformatted(ui::tr("Place a prefab from the Asset Browser to inspect its overrides."));
    if(ui::button(ui::tr("Undo source application")))session_->edit("prefab.undo-apply");observeWidget("prefab.undo-apply");ImGui::SameLine();
    if(ui::button(ui::tr("Redo source application")))session_->edit("prefab.redo-apply");observeWidget("prefab.redo-apply");
    ImGui::TextWrapped(ui::tr("Scene overrides use normal Undo/Redo. Source undo requires the affected scenes and source to retain their application versions."));
    ImGui::EndDisabled();ImGui::End();
}
}
#endif
