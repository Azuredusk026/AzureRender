#include "StoryAssetBar.hpp"
#include "StoryControls.hpp"
#include "StoryWritingTools.hpp"
#include "StoryNodeEdit.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "runtime/StoryDirector.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>
#include <filesystem>

namespace azurerender::story {
namespace {
constexpr auto pickerName = "##story-asset-picker";
using Json = nlohmann::json;

void reveal(const NodeEdit& edit,const char* kind,const std::string& id,const char* panel) {
    if (!edit.session.edit("reference.reveal",{{"kind",kind},{"id",id}})) {
        edit.error=edit.session.lastError();
        return;
    }
    auto& workspace=edit.session.workspace();
    workspace.setVisible(panel,true);
    workspace.requestPanelFocus(panel);
    edit.error.clear();
}
} // namespace

bool AssetBar::picker(const NodeEdit& edit) {
    const auto dpi=edit.ui.dpi;
    ImGui::SetNextWindowSizeConstraints({310*dpi,0},{540*dpi,400*dpi});
    if (!ImGui::BeginPopup(pickerName)) return false;
    ImGui::SeparatorText(label("Story Assets","故事資產"));
    if (ImGui::IsWindowAppearing()) {
        filter_.Clear();
        ImGui::SetKeyboardFocusHere();
    }
    ui::searchField("##story-filter",label("Search Project","搜尋專案"),filter_);
    edit.ui.observe("story.asset.search");
    std::vector<std::pair<std::string,std::string>> paths;
    for (const auto& [uuid,record] : edit.session.context().assets().records()) {
        if (record.virtualPath.rfind("assets:/",0)==0 && isStoryPath(record.virtualPath) &&
            filter_.PassFilter(record.virtualPath.c_str()))
            paths.emplace_back(record.virtualPath.substr(8),uuid);
    }
    std::sort(paths.begin(),paths.end());
    if (paths.empty()) ImGui::TextDisabled("%s",label("No matching Story Assets.","找不到相符的故事資產。"));
    std::string selected;
    const bool follow=!narrative::source(edit.session).asset().empty() &&
                      ImGui::Selectable(label("Follow Scene","跟隨場景"));
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(paths.size()));
    while (clipper.Step()) for (int i=clipper.DisplayStart; i<clipper.DisplayEnd; ++i) {
        const auto& [path,asset]=paths[i];
        ImGui::PushID(asset.c_str());
        if (ImGui::Selectable(path.c_str(),asset==narrative::source(edit.session).asset())) selected=asset;
        edit.ui.observe("story.asset.pick."+asset);
        ImGui::PopID();
    }
    ImGui::EndPopup();
    if (follow) return edit.apply("story.scene",Json::object());
    return !selected.empty() && edit.apply("story.open",{{"asset",selected}});
}

void AssetBar::empty(const NodeEdit& edit,bool idle) {
    const bool available=idle && edit.session.context().isProject();
    const auto* hint=label("Open a project in Edit mode.","請在編輯模式開啟專案。");
    const auto pos=ImGui::GetCursorScreenPos();
    const auto size=ImGui::GetContentRegionAvail();
    if (edit.ui.observeRect) edit.ui.observeRect("story.asset.empty",{pos.x,pos.y,size.x,size.y});
    const auto action=ui::emptyStateCard({
        ui::tr("Story Graph"),
        label("Story assets live in Project and attach to a GameObject via the Story Director component.",
              "故事資產存放在專案中。透過故事導演元件，將資產掛載到遊戲物件。"),
        label("Create Story & Attach to Scene","建立故事並掛載到場景"),
        label("Open Existing Story…","開啟現有故事…"),
        !available,!available,
        available ? label("Create a Story Asset and a Story Director.","建立故事資產與故事導演。") : hint,
        available ? label("Choose a Story Asset from Project.","選取專案中的故事資產。") : hint
    });
    if (action==ui::EmptyStateAction::Primary) edit.apply("story.create",{{"attachToScene",true}});
    if (action==ui::EmptyStateAction::Secondary) ImGui::OpenPopup(pickerName);
    picker(edit);
}

bool AssetBar::bound(const NodeEdit& edit,const Json& snapshot,bool idle) {
    auto& source=narrative::source(edit.session);
    const bool standalone=!source.asset().empty();
    const auto& nodes=edit.session.context().scene().nodes;
    const auto it=std::find_if(nodes.begin(),nodes.end(),[&](const auto& node){return node.id==source.director();});
    const auto reference=snapshot.at("reference").get<std::string>();
    const auto name=std::filesystem::u8path(reference).filename().u8string();
    const auto pos=ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!idle);
    const auto action=ui::assetBindingBar({name,it!=nodes.end() ? it->name : "",source.dirty(),{}});
    edit.ui.observe("story.asset.save");
    if (edit.ui.observeRect) {
        // The shared first strip starts in the panel padding. Measure the whole row, not just Save.
        const float height=std::max(26.F*edit.ui.dpi,ImGui::GetFrameHeight()+1.F);
        const float bottom=ImGui::GetCursorScreenPos().y-ImGui::GetStyle().ItemSpacing.y;
        edit.ui.observeRect("story.asset.binding",{pos.x,bottom-height,ImGui::GetItemRectMax().x-pos.x,height});
    }
    ImGui::EndDisabled();
    if (action==ui::AssetBindingAction::SelectObject) reveal(edit,"node",source.director(),"outliner");
    if (action==ui::AssetBindingAction::Ping) reveal(edit,"asset",standalone ? source.asset() : reference,"assets");
    if (action==ui::AssetBindingAction::Save) {
        const bool dirty=source.dirty();
        if (!edit.apply("story.save",Json::object())) return false;
        edit.session.log((dirty ? label("Story saved","已儲存故事") :
                                  label("Story is up to date","故事已是最新版本"))+std::string("  ")+name);
        return true;
    }
    return false;
}

void AssetBar::menu(const NodeEdit& edit,Tool& action) const {
    const auto& source=narrative::source(edit.session);
    if (menuItem(edit,"story.asset.open",label("Open Story…","開啟故事…"),
                 label("Choose a Story Asset or follow the scene.","選取故事資產，或恢復跟隨場景。")))
        action=Tool::Open;
    const bool canRevert=!source.asset().empty() && source.dirty();
    if (menuItem(edit,"story.asset.revert",label("Revert…","還原…"),canRevert ?
                 label("Discard changes and reload this asset from disk.","放棄變更並從磁碟重新載入資產。") :
                 label("Revert requires unsaved changes to a Story Asset.","獨立故事資產有未儲存的變更時才能還原。"),canRevert))
        action=Tool::Revert;
    if (source.asset().empty() || !source.director().empty()) return;
    if (menuItem(edit,"story.asset.attach",label("Attach to Scene","掛載到場景"),
                 label("Create a GameObject with a Story Director.","建立含故事導演元件的遊戲物件。")))
        action=Tool::Attach;
    auto& context=edit.session.context();
    const auto* target=context.selectedNode();
    if (!target) return;
    const auto data=context.componentData(target->id,game::StoryDirector::type);
    const bool available=!data.is_object() || data.value("storyAsset","").empty();
    if (menuItem(edit,"story.asset.attachSelected",label("Attach to Selected","掛載到所選物件"),available ?
                 label("Use the selected GameObject as the director.","在選取的遊戲物件上掛載故事導演。") :
                 label("The selected director already has a story.","所選導演已有故事。"),available))
        action=Tool::AttachSelected;
}

bool AssetBar::dialogs(const NodeEdit& edit,Tool action) {
    if (action==Tool::Attach) return edit.apply("story.attach",Json::object());
    if (action==Tool::AttachSelected) {
        if (const auto* target=edit.session.context().selectedNode())
            return edit.apply("story.attach",{{"node",target->id}});
    }
    if (action==Tool::Open) ImGui::OpenPopup(pickerName);
    if (picker(edit)) return true;
    if (action==Tool::Revert) ImGui::OpenPopup("##story-revert");
    if (!ImGui::BeginPopup("##story-revert")) return false;
    ImGui::TextUnformatted(label("Discard unsaved story changes?","放棄尚未儲存的故事變更？"));
    bool changed=false;
    if (ui::button(label("Discard","放棄"),{ui::ButtonVariant::Danger,false,false,
                   label("Restore the saved story and its layout.","還原已儲存的故事與配置。")})) {
        changed=edit.apply("story.revert",Json::object());
        ImGui::CloseCurrentPopup();
    }
    edit.ui.observe("story.asset.revert.confirm");
    ImGui::SameLine();
    if (ui::button(label("Cancel","取消"),{ui::ButtonVariant::Default,false,false,
                   label("Keep editing this draft.","繼續編輯目前的草稿。")})) ImGui::CloseCurrentPopup();
    edit.ui.observe("story.asset.revert.cancel");
    ImGui::EndPopup();
    return changed;
}
} // namespace azurerender::story
