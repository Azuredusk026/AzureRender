#include "ui/localization/Localization.hpp"
#include "CorePanels.hpp"
#include "editor/PanelContext.hpp"
#include "editor/shell/HierarchyClipboard.hpp"
#include "ui/Widgets.hpp"
#include "ui/AdvancedInfo.hpp"
#include "ui/UiScopes.hpp"
#include "editor/ui/ObjectCreationMenu.hpp"
#include "reflection/Registry.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
namespace azurerender {
#ifndef IMGUI_HAS_DOCK
namespace {
void setFallbackPanelRect(float x,float y,float width,float height) {
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x*x,display.y*y},ImGuiCond_Always);
    ImGui::SetNextWindowSize({display.x*width,display.y*height},ImGuiCond_Always);
}
}
#endif
void OutlinerPanel::requestRename() {
    auto& session = services_.session;
    const auto& context = session.context();
    if (session.playing() || session.building() || context.selectedNodes().size() != 1) {
        services_.notifications.toasts.post("rename-unavailable",
            ui::tr(session.playing() || session.building() ? "请先停止预览或等待构建完成。" :
                   "名称只能逐个修改，请只选择一个对象。"), ui::StatusKind::Info);
        return;
    }
    const auto& node = *context.selectedNode();
    presentation.rename_ = OutlinerPanelState::Rename{context.documentId(), node.id, node.name};
    session.selection().requestReveal();
}

void OutlinerPanel::commitRename() {
    auto& state = presentation.rename_;
    if (!state) return;
    const auto edit = std::move(*state);
    state.reset();
    auto& session = services_.session;
    const auto& context = session.context();
    const auto* node = context.selectedNode();
    if (session.playing() || session.building() || context.documentId() != edit.document ||
        context.selectedNodes().size() != 1 || !node || node->id != edit.node) return;
    const auto blank = [](const std::string& text) {
        const char* p = text.data();
        const char* end = p + text.size();
        while (p < end) {
            unsigned int c = 0;
            const int length = ImTextCharFromUtf8(&c, p, end);
            if (length <= 0) break;
            if (c > 0x20 && c != 0xA0 && c != 0x1680 && (c < 0x2000 || c > 0x200B) &&
                c != 0x202F && c != 0x205F && c != 0x3000 && c != 0xFEFF) return false;
            p += length;
        }
        return true;
    };
    if (blank(edit.value)) {
        const auto* warning = ui::tr("对象名称不能为空。");
        services_.notifications.toasts.post("rename-empty", warning, ui::StatusKind::Warning);
        RuntimeDiagnostics::instance().warning("editor.rename", warning);
        return;
    }
    if (edit.value == node->name) return;
    if (!session.edit("node.rename", {{"value", edit.value}}))
        services_.notifications.toasts.post("rename-error", session.lastError(), ui::StatusKind::Error);
}

void OutlinerPanel::commitBlurredRename() {
    // A row above the edit (or another dock) can change selection before ImGui
    // visits InputText. Finish the old target before routing this frame's click.
    auto& state = presentation.rename_;
    if (!state || state->focus) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        state.reset();
        return;
    }
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (ImGui::GetIO().AppFocusLost || !services_.workspace.visible("outliner") ||
        (clicked && !ImGui::IsMouseHoveringRect(state->min, state->max, false))) commitRename();
}

void OutlinerPanel::draw(PanelContext& panelContext) {
    const auto& view=panelContext.view();
#ifndef IMGUI_HAS_DOCK
    setFallbackPanelRect(0.0F, 0.0F, 0.20F, 0.72F);
#endif
    auto& rename = presentation.rename_;
    if(!ImGui::Begin(ui::tr("Hierarchy###outliner"),services_.workspace.open("outliner"))){
        if (rename && !rename->focus) commitRename();
        ImGui::End();
        return;
    }
    {const auto p=ImGui::GetWindowPos(),s=ImGui::GetWindowSize();services_.widgets["outliner.drop-region"]={p.x,p.y,s.x,s.y};}
    auto& filter=presentation.outlinerFilter_;
    auto& beforeReveal=presentation.beforeReveal_;
    if(beforeReveal && beforeReveal->document!=view.documentId())beforeReveal.reset();
    if(ui::searchField("##Search objects",ui::tr("搜索对象"),filter))beforeReveal.reset();
    services_.observe("outliner.search");
    const auto& nodes = view.scene().nodes;
    std::function<void()> pending;
    const bool writable=!services_.session.playing()&&!services_.session.building();
    const auto* lockReason = ui::tr("请先停止预览或等待构建完成。");
    const auto createMenu=[&](const char* popup,const std::string& parent,const char* destination){
        if(!ImGui::BeginPopup(popup))return;
        if(destination)ImGui::TextDisabled("%s",destination);
        ui::objectCreationMenu(services_.session.nodePresets().describe(),[&](const auto& preset){pending=[this,preset,parent]{services_.session.edit("node.create-preset",{{"preset",preset},{"parent",parent}});};},[&](const auto& id){services_.observe(id);});
        ImGui::EndPopup();
    };
    const auto* parent=view.selectedNode();
    if (rename && (!writable || rename->document != view.documentId() ||
                   view.selectedNodes().size() != 1 || !parent || parent->id != rename->node)) rename.reset();
    const auto fullWidth = ui::buttonWidth(ui::tr("创建顶层对象")) + ui::buttonWidth(ui::tr("创建子对象"))
                           + ImGui::GetStyle().ItemSpacing.x;
    const bool narrow = ImGui::GetContentRegionAvail().x < fullWidth;
    const auto* rootLabel = ui::tr(narrow ? "+ 顶层" : "创建顶层对象");
    const auto* childLabel = ui::tr(narrow ? "+ 子级" : "创建子对象");
    ImGui::BeginDisabled(!writable);
    if(ui::button(rootLabel))ImGui::OpenPopup("outliner-create-root");
    services_.observe("outliner.create");
    if (narrow && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ui::tr("创建顶层对象"));
    ui::disabledHint(!writable, lockReason);
    ui::nextToolbarItem(ui::buttonWidth(childLabel));
    ui::ButtonOptions childOptions;
    childOptions.disabled=parent==nullptr;
    if (writable && parent) childOptions.tooltip = parent->name;
    if(ui::button(childLabel,childOptions))ImGui::OpenPopup("outliner-create-child");
    services_.observe("outliner.create-child");
    ui::disabledHint(!writable || !parent, writable ? ui::tr("先选择父对象") : lockReason);
    createMenu("outliner-create-root",{},nullptr);
    if(parent)createMenu("outliner-create-child",parent->id,parent->name.c_str());
    ImGui::EndDisabled();
    std::string reveal;
    if(panelContext.selection().consumeReveal()) {
        reveal=panelContext.selection().active();
        if(!reveal.empty())presentation.openNodeIds_.insert(reveal);
        auto parent=reveal;
        while(!parent.empty()) {
            auto it=std::find_if(nodes.begin(),nodes.end(),[&](const auto& node){return node.id==parent;});
            if(it==nodes.end())break;
            parent=it->parentId;if(!parent.empty())presentation.openNodeIds_.insert(parent);
        }
        const auto active=std::find_if(nodes.begin(),nodes.end(),[&](const auto& node){return node.id==reveal;});
        if(active!=nodes.end() && filter.IsActive() && !filter.PassFilter(active->name.c_str()) && !filter.PassFilter(active->id.c_str())){
            beforeReveal=OutlinerPanelState::SearchLocation{view.documentId(),filter.InputBuf};
            filter.Clear();
        }
    }
    if(beforeReveal){
        const bool restore=ui::button(ui::tr("返回搜索结果"));
        services_.observe("outliner.return-to-search");
        if(restore){
            ImStrncpy(filter.InputBuf,beforeReveal->text.c_str(),sizeof(filter.InputBuf));
            filter.Build();
            beforeReveal.reset();
        }
    }
    std::vector<std::string> visible;
    std::optional<nlohmann::json> drop;
    const auto acceptDrop=[&](const std::string& parent,const std::string& before=std::string()) {
        if(!writable)return;
        if(ImGui::BeginDragDropTarget()) {
            if(const auto* payload=ImGui::AcceptDragDropPayload("AZURE_NODE")) {
                const std::string id=static_cast<const char*>(payload->Data);
                std::vector<std::string> ids;
                for(auto index:view.selectedNodes())ids.push_back(nodes.at(index).id);
                if(std::find(ids.begin(),ids.end(),id)==ids.end())ids={id};
                drop={{"ids",ids},{"parent",parent},{"before",before}};
            }
            ImGui::EndDragDropTarget();
        }
    };
    ImGui::Separator();
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, (narrow ? 10.F : 16.F)*services_.dpi);
    ImGui::BeginChild("hierarchy-list",{0,0});
    const auto sceneLabel=services_.session.context().scenePath().stem().u8string()+(services_.session.context().dirty()?" *":"")+"###scene-container";
    if(!reveal.empty())ImGui::SetNextItemOpen(true,ImGuiCond_Always);
    const bool sceneOpen=ImGui::TreeNodeEx(sceneLabel.c_str(),ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_OpenOnArrow);
    services_.observe("hierarchy.root");acceptDrop("");
    if(ImGui::IsItemClicked()&&!ImGui::IsItemToggledOpen()&&!ImGui::GetDragDropPayload())panelContext.selection().set({});
    if(ImGui::IsItemHovered())ImGui::SetTooltip(ui::tr("场景容器：拖入对象可移到场景顶层"));
    const auto pasteItem = [&](const std::string& target) {
        const bool enabled = writable && services_.clipboard.hasData(services_.session);
        const auto* label = ui::tr(target.empty() ? "粘贴到场景顶层" : "粘贴为子对象");
        if (ImGui::MenuItem(label, nullptr, false, enabled))
            pending = [this, target] { services_.clipboard.pasteTo(services_.session, services_.notifications, target); };
        services_.observe(target.empty() ? "outliner.paste-root" : "outliner.paste-child");
        ui::disabledHint(!enabled, writable ? ui::tr("请先复制当前场景中的对象。") : lockReason);
    };
    const auto dragItem=[&](const SceneNode& node) {
        if(ImGui::BeginPopupContextItem(ui::tr("Object actions"))){
            const auto id=node.id;
            const auto select=[this,id]{services_.session.selection().set({id});};
            if(ImGui::MenuItem(ui::tr("重命名"),"F2",false,writable))pending=[this,select]{select();requestRename();};
            services_.observe("outliner.rename");
            ui::disabledHint(!writable, lockReason);
            if(ImGui::MenuItem(ui::tr("聚焦对象"),services_.session.settings().get("editor.shortcuts.frame").get<std::string>().c_str()))pending=[this,select]{select();services_.session.edit("viewport.frame-selection");};
            ui::identityMenu(ui::tr("对象标识"), id, "outliner", services_.observe, services_.copyId);
            if (ImGui::MenuItem(ui::tr("复制"), "Ctrl+C", false, writable)) {
                const bool included = std::any_of(view.selectedNodes().begin(), view.selectedNodes().end(),
                    [&](auto index) { return nodes[index].id == id; });
                pending = [this, select, included] {
                    if (!included) select();
                    services_.clipboard.copy(services_.session, services_.notifications);
                };
            }
            services_.observe("outliner.copy");
            ui::disabledHint(!writable, lockReason);
            pasteItem(id);
            if(ImGui::MenuItem(ui::tr("创建副本"),"Ctrl+D",false,writable))pending=[this,select]{select();services_.session.edit("node.duplicate");};
            services_.observe("outliner.duplicate");
            ui::disabledHint(!writable, lockReason);
            if(ImGui::MenuItem(ui::tr("删除"),"Delete",false,writable))pending=[this,select]{select();services_.session.edit("node.delete");};
            services_.observe("outliner.delete");
            ui::disabledHint(!writable, lockReason);
            if(ImGui::BeginMenu(ui::tr("创建子对象"),writable)){
                ui::objectCreationMenu(services_.session.nodePresets().describe(),[&](const auto& preset){pending=[this,preset,id]{services_.session.edit("node.create-preset",{{"preset",preset},{"parent",id}});};});ImGui::EndMenu();
            }
            ui::disabledHint(!writable, lockReason);
            if(ImGui::BeginMenu(ui::tr("创建根对象"),writable)){
                ui::objectCreationMenu(services_.session.nodePresets().describe(),[&](const auto& preset){pending=[this,preset]{services_.session.edit("node.create-preset",{{"preset",preset}});};});ImGui::EndMenu();
            }
            ui::disabledHint(!writable, lockReason);
            const bool canExport = writable && view.isProject() && !services_.session.context().dirty();
            if (ImGui::MenuItem(ui::tr("导出子树"), nullptr, false, canExport))
                pending = [this, id] { services_.exportSelection({{"node", id}}); };
            services_.observe("outliner.export");
            const auto* reason = !writable ? lockReason : !view.isProject() ?
                ui::tr("请先打开项目，再导出对象子树。") : ui::tr("请先保存场景修改，再导出对象子树。");
            if (ui::disabledHint(!canExport, reason)) services_.observe("hint.outliner.export");
            ImGui::EndPopup();
        }
        if(ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("AZURE_NODE",node.id.c_str(),node.id.size()+1);
            ImGui::TextUnformatted(node.name.c_str());ImGui::EndDragDropSource();
        }
        // The top edge inserts a sibling; the row body parents the drop.
        const bool sibling=ImGui::GetIO().MousePos.y<ImGui::GetItemRectMin().y+5*services_.dpi;
        if(sibling && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::GetDragDropPayload()) {
            const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(a,{b.x,a.y},ImGui::GetColorU32(ImGuiCol_DragDropTarget),2*services_.dpi);
        }
        acceptDrop(sibling?node.parentId:node.id,sibling?node.id:std::string());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(ui::tr("%s\n双击聚焦对象"), node.name.c_str());
    };
    const auto collect=[&](const auto& self,const std::string& parent)->void {
        for(const auto& node:nodes)if(node.parentId==parent){visible.push_back(node.id);if(presentation.openNodeIds_.count(node.id))self(self,node.id);}
    };
    if(filter.IsActive()) {
        for(const auto& node:nodes)if(filter.PassFilter(node.name.c_str())||filter.PassFilter(node.id.c_str()))visible.push_back(node.id);
    }else collect(collect,"");
    if(visible.empty() && filter.IsActive()){
        ui::emptyState(ui::tr("没有匹配的对象"),ui::tr("清除搜索后查看场景层级。"));
        if(ui::button(ui::tr("清除搜索")))filter.Clear();
        services_.observe("outliner.clear-search");
    }
    std::string referenceCandidate;
    const auto selectionClick=[&](const SceneNode& node) {
        const auto& io=ImGui::GetIO();
        if(services_.session.references().active()&&ImGui::IsItemClicked()) {
            referenceCandidate=node.id;
        }else if(ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !io.KeyCtrl && !io.KeyShift) {
            panelContext.selection().set({node.id});services_.session.edit("viewport.frame-selection");
        }else if(ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            services_.session.edit("selection.click",{{"id",node.id},{"ctrl",io.KeyCtrl},{"shift",io.KeyShift},{"visible",visible}});
        }
        if(node.id==reveal)ImGui::SetScrollHereY(.5F);
    };
    const auto label=[&](const SceneNode& node, bool branch = false) {
        auto text = node.name;
        const auto width = std::max(16.F, ImGui::GetContentRegionAvail().x -
                                     (branch ? ImGui::GetTreeNodeToLabelSpacing() : 0.F));
        if(ImGui::CalcTextSize(text.c_str()).x<=width)return text;
        while(!text.empty()&&ImGui::CalcTextSize((text+"...").c_str()).x>width){
            auto end=text.size()-1;while(end>0&&(static_cast<unsigned char>(text[end])&0xc0)==0x80)--end;text.resize(end);
        }return text+"...";
    };
    const auto selected=[&](std::size_t index){return std::find(view.selectedNodes().begin(),view.selectedNodes().end(),index)!=view.selectedNodes().end();};
    bool drewRename = false, finishRename = false;
    const auto renameRow = [&](const SceneNode& node) {
        if (!rename || node.id != rename->node) return false;
        drewRename = true;
        if (rename->focus) ImGui::SetKeyboardFocusHere();
        // Match the normal tree row so the next row stays under the mouse on blur.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.F * services_.dpi, 0.F));
        ImGui::SetNextItemWidth(-1);
        const bool submit = ui::inputText("##rename", rename->value,
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        services_.observe("outliner.rename-input");
        if (rename->focus) ImGui::SetScrollHereY(.5F);
        rename->focus = false;
        rename->min = ImGui::GetItemRectMin();
        rename->max = ImGui::GetItemRectMax();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) rename.reset();
        else finishRename = submit || ImGui::IsItemDeactivated();
        return true;
    };
    const auto drawNode=[&](const auto& self,const std::string& parent)->void {
        for(std::size_t index=0;index<nodes.size();++index) {
            const auto& node=nodes[index];if(node.parentId!=parent)continue;
            const bool children=std::any_of(nodes.begin(),nodes.end(),[&](const auto& child){return child.parentId==node.id;});
            ImGui::PushID(node.id.c_str());bool open=false;
            if (renameRow(node)) {
                if (children && presentation.openNodeIds_.count(node.id)) {
                    ImGui::Indent();
                    self(self, node.id);
                    ImGui::Unindent();
                }
                ImGui::PopID();
                continue;
            }
            if(children) {
                ImGui::SetNextItemOpen(presentation.openNodeIds_.count(node.id)>0,ImGuiCond_Always);
                open=ImGui::TreeNodeEx(label(node, true).c_str(),ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_SpanAvailWidth|(selected(index)?ImGuiTreeNodeFlags_Selected:0));
                if(open)presentation.openNodeIds_.insert(node.id);else presentation.openNodeIds_.erase(node.id);
            }else ImGui::Selectable(label(node).c_str(),selected(index),0,{ImGui::GetContentRegionAvail().x,0});
            services_.observe("node."+node.id);selectionClick(node);dragItem(node);
            if(open){self(self,node.id);ImGui::TreePop();}ImGui::PopID();
        }
    };
    if(sceneOpen) {
    if(filter.IsActive()) {
        for(std::size_t index=0;index<nodes.size();++index)if(std::find(visible.begin(),visible.end(),nodes[index].id)!=visible.end()) {
            ImGui::PushID(nodes[index].id.c_str());
            if (renameRow(nodes[index])) { ImGui::PopID(); continue; }
            ImGui::Selectable(label(nodes[index]).c_str(),selected(index),0,{ImGui::GetContentRegionAvail().x,0});
            services_.observe("node."+nodes[index].id);selectionClick(nodes[index]);dragItem(nodes[index]);
            ImGui::SameLine();ImGui::TextDisabled("%s",nodes[index].resourceId.empty()?ui::tr("Node"):ui::tr("mesh"));ImGui::PopID();
        }
    }else drawNode(drawNode,"");
    ImGui::TreePop();
    }
    if (!drewRename || finishRename) commitRename();
    ImGui::InvisibleButton("##root-drop-space",{ImGui::GetContentRegionAvail().x,std::max(24.F,ImGui::GetContentRegionAvail().y)});
    services_.observe("hierarchy.empty");acceptDrop("");
    if(ImGui::IsItemClicked()&&!ImGui::GetDragDropPayload())panelContext.selection().set({});
    if(ImGui::BeginPopupContextItem(ui::tr("Hierarchy creation"))){
        pasteItem("");
        ImGui::Separator();
        ImGui::BeginDisabled(!writable);
        ui::objectCreationMenu(services_.session.nodePresets().describe(),
            [&](const auto& preset) {
                pending = [this, preset] { services_.session.edit("node.create-preset", {{"preset", preset}}); };
            }, [&](const auto&) { ui::disabledHint(!writable, lockReason); });
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if(!referenceCandidate.empty())services_.session.edit("reference.deliver",{{"kind","node"},{"id",referenceCandidate}});
    ImGui::End();
    if(drop)services_.session.edit("node.move",*drop);
    if(pending)pending();
}


}
#endif
