#include "StoryAssetBar.hpp"
#include "StoryLabels.hpp"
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
        !available,!available,hint,hint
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
    const auto action=drawSharedWidget([&] {
        return ui::assetBindingBar({name,it!=nodes.end() ? it->name : "",source.dirty(),{}});
    });
    edit.ui.observe("story.asset.save");
    if (edit.ui.observeRect) {
        const auto end=ImGui::GetItemRectMax();
        edit.ui.observeRect("story.asset.binding",{pos.x,pos.y,end.x-pos.x,end.y-pos.y});
    }
    ImGui::EndDisabled();
    if (action==ui::AssetBindingAction::SelectObject) reveal(edit,"node",source.director(),"outliner");
    if (action==ui::AssetBindingAction::Ping) reveal(edit,"asset",standalone ? source.asset() : reference,"assets");
    if (action==ui::AssetBindingAction::Save) return edit.apply("story.save",Json::object());
    ImGui::Separator();
    ImGui::BeginDisabled(!idle);
    if (ui::button(label("Open Story…","開啟故事…"))) ImGui::OpenPopup(pickerName);
    edit.ui.observe("story.asset.open");
    bool changed=picker(edit);
    if (!changed && standalone && source.director().empty()) {
        const auto* attach=label("Attach to Scene","掛載到場景");
        ui::nextToolbarItem(ui::buttonWidth(attach));
        if (ui::button(attach,{ui::ButtonVariant::Primary})) changed=edit.apply("story.attach",Json::object());
        edit.ui.observe("story.asset.attach");
        const auto& context=edit.session.context();
        if (const auto* target=context.selectedNode(); target && !changed) {
            const auto data=context.componentData(target->id,game::StoryDirector::type);
            if (!data.is_object() || data.value("storyAsset","").empty()) {
                const auto* selected=label("Attach to Selected","掛載到所選物件");
                ui::nextToolbarItem(ui::buttonWidth(selected));
                const auto id=target->id;
                if (ui::button(selected)) changed=edit.apply("story.attach",{{"node",id}});
                edit.ui.observe("story.asset.attachSelected");
            }
        }
    }
    if (standalone) {
        const auto* revert=label("Revert…","還原…");
        ui::nextToolbarItem(ui::buttonWidth(revert));
        if (ui::button(revert,{ui::ButtonVariant::Default,false,!source.dirty()})) ImGui::OpenPopup("##story-revert");
        edit.ui.observe("story.asset.revert");
        if (ImGui::BeginPopup("##story-revert")) {
            ImGui::TextUnformatted(label("Discard unsaved story changes?","放棄尚未儲存的故事變更？"));
            if (ui::button(label("Discard","放棄"),{ui::ButtonVariant::Danger})) {
                changed=edit.apply("story.revert",Json::object());
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ui::button(label("Cancel","取消"))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    ImGui::EndDisabled();
    return changed;
}
} // namespace azurerender::story
