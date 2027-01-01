#include "GraphPanel.hpp"
#include "platform/PathSelection.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace azurerender::material_graph {
namespace {
using Style=ui::ButtonVariant;

float segmentWidth(const char* text) {
    return std::max(ImGui::GetFrameHeight(),ui::buttonWidth(text));
}
}

void GraphPanel::toolbar(const EditorPanelUi& ui) {
    const auto& context=session_.context();
    const auto* graph=doc().graph();
    const char* noGraph=graph ? nullptr : caption("Open a Shader Graph first.","請先開啟著色器圖。");
    const char* noProject=context.isProject() ? nullptr : ui::tr("Open a project first.");
    const char* busy=doc().pending() ? caption("Save the current graph or wait for compilation.","請先儲存目前的圖，或等待編譯完成。") : noProject;
    const auto* graphTitle=caption("Graph","節點圖");
    const auto* graphHelp=caption("Edit the material graph and preview its output.","編輯材質節點圖並預覽輸出。");
    const auto* cameraTitle=caption("Cameras","攝影機");
    const auto* cameraHelp=caption("Preview cameras and edit local volumes.","預覽攝影機並調整局部體積。");
    const auto* fit=caption("Fit","適應視窗");
    const auto* fitHelp=caption("Frame all nodes in the graph (F).","顯示圖中全部節點（F）。");
    std::string_view action;
    if (ui::beginToolbarStrip("##shader-tools")) {
        const auto start=ImGui::GetCursorScreenPos();
        const float gap=ImGui::GetStyle().ItemSpacing.x;
        const float moreX=start.x+std::max(0.F,ImGui::GetContentRegionAvail().x-std::ceil(ImGui::GetFrameHeight()*1.2F));
        const float first=segmentWidth(graphTitle), second=segmentWidth(cameraTitle);
        const bool showTabs=moreX-start.x>=first+second+gap;
        if (showTabs) {
            int view=camerasTab_ ? 1 : 0;
            if (ui::segmentedControl("##shader-view",{graphTitle,cameraTitle},view)) camerasTab_=view==1;
            const auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
            if (ui.observeRect) {
                ui.observeRect("mg.graph",{a.x,a.y,first,b.y-a.y});
                ui.observeRect("mg.cameras",{a.x+first,a.y,b.x-a.x-first,b.y-a.y});
            }
            hint(ImGui::GetMousePos().x<a.x+first ? graphHelp : cameraHelp);
        }
        const bool showFit=showTabs && moreX-start.x>=first+second+3*gap+1+ui::buttonWidth(fit);
        const char* cannotFit=camerasTab_ ? caption("Switch to Graph to frame nodes.","切換至節點圖以顯示全部節點。") : noGraph;
        if (showFit) {
            ui::toolbarSeparator();
            if (ui::button(fit,{Style::Toolbar,false,cannotFit!=nullptr,cannotFit ? cannotFit : fitHelp})) action="fit";
            ui.observe("mg.fit");
        }
        if (showTabs) ImGui::SameLine();
        ImGui::SetCursorScreenPos({moreX,start.y});
        ui::toolbarOverflowMenu("##shader-actions",[&] {
            const auto item=[&](const char* title,const char* key,const char* help,const char* reason=nullptr,bool checked=false) {
                if (ImGui::MenuItem(title,nullptr,checked,!reason)) action=key;
                ui.observe(std::string("mg.")+key);
                hint(reason ? reason : help);
            };
            if (!showTabs) {
                item(graphTitle,"graph",graphHelp,nullptr,!camerasTab_);
                item(cameraTitle,"cameras",cameraHelp,nullptr,camerasTab_);
            }
            if (!showFit) item(fit,"fit",fitHelp,cannotFit);
            if (!showFit) ImGui::Separator();
            if (!camerasTab_) {
                item(caption("Add Node…","新增節點…"),"add",caption("Add a node using automatic layout.","使用自動配置新增節點。"),noGraph);
                item(caption("Disconnect","中斷連線"),"disconnect",caption("Remove the selected connection.","移除所選連線。"),
                     graph && canvas_.selectedEdge<graph->wires.size() ? nullptr : caption("Select a connection first.","請先選取連線。"));
                const bool editable=graph && std::any_of(graph->nodes.begin(),graph->nodes.end(),[&](const auto& node) {
                    return node.id==canvas_.selectedNode && node.type().output!=Type::Surface;
                });
                item(caption("Delete Node","刪除節點"),"remove",caption("Delete the selected node and its connections.","刪除所選節點及相關連線。"),
                     editable ? nullptr : caption("Select a node other than the surface output.","請選取表面輸出以外的節點。"));
                ImGui::Separator();
                item(caption("Open…","開啟…"),"browse",caption("Choose a Shader Graph from the project.","從專案中選取著色器圖。"),busy);
                item(caption("New Shader Graph","新增著色器圖"),"new",caption("Create and open a new Shader Graph.","建立並開啟新的著色器圖。"),busy);
                const auto folder=caption("Folder for new graphs\n","新圖的存放資料夾\n")+
                                  (directory_.empty() ? std::string(ui::tr("Assets")) : directory_.u8string());
                item(caption("Folder…","資料夾…"),"folder",folder.c_str(),noProject);
            } else {
                item(caption("Save Scene","儲存場景"),"save-scene",caption("Save scene and volume edits.","儲存場景與體積的變更。"),noProject);
            }
            ImGui::Separator();
            item(ui::tr("Undo"),"undo",caption("Undo the last edit.","復原上一步編輯。"),context.canUndo()?nullptr:caption("Nothing to undo.","沒有可復原的操作。"));
            item(ui::tr("Redo"),"redo",caption("Repeat the last undone edit.","重做上次復原的編輯。"),context.canRedo()?nullptr:caption("Nothing to redo.","沒有可重做的操作。"));
            ImGui::Separator();
            item(expanded_ ? caption("Dock","停靠") : ui::tr("Expand"),"expand",expanded_ ?
                 caption("Return to the docked panel.","返回停靠面板。") : caption("Expand the Shader Graph workspace.","展開著色器圖工作區。"));

            // Keep tall menus on screen after their contents have been measured.
            const auto* popupWork = ImGui::GetWindowViewport();
            const auto popupPos = ImGui::GetWindowPos();
            const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
            const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
            if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
        },caption("More Shader Graph actions","更多著色器圖操作"));
        ui.observe("mg.overflow");
    }
    ui::endToolbarStrip();
    ui.observe("mg.toolbar");

    // Popups must be opened in the panel's ID scope, after the menu closes.
    if (action=="graph" || action=="cameras") camerasTab_=action=="cameras";
    else if (action=="fit") canvas_.focus=ui::GraphFocus::FitAll;
    else if (action=="expand") expanded_=!expanded_;
    else if (action=="undo" || action=="redo") {
        if (run(action=="undo" ? "history.undo" : "history.redo")) canvas_.focus=ui::GraphFocus::FitAll;
    } else if (action=="save-scene") run("document.save");
    else if (action=="new") createGraph();
    else if (action=="browse") {
        choices_=Source::choices(context);
        reference_=doc().source().displayPath();
        ImGui::OpenPopup("##choose-graph");
    } else if (action=="folder") {
        PathSelectionRequest request;
        request.title=caption("Choose a folder for Shader Graph assets","選擇著色器圖資產的資料夾");
        request.directory=true;
        request.initialDirectory=directory_.empty() ? context.project().file.parent_path() : directory_;
        const auto choice=choosePath(request);
        if (!choice.cancelled) {
            if (!choice.diagnostic.empty()) error_=choice.diagnostic;
            else {
                Source::unusedFile(context,choice.path,true);
                directory_=choice.path;
                error_.clear();
            }
        }
    } else if (action=="add") ImGui::OpenPopup("##add");
    else if (action=="disconnect" && graph) disconnect(*graph,canvas_.selectedEdge);
    else if (action=="remove" && run("mg.remove",{{"node",canvas_.selectedNode},{"revision",doc().revision()}})) canvas_={};

    if (ImGui::BeginPopup("##choose-graph")) {
        assets(ui);
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##add")) {
        addNode(ui);
        ImGui::EndPopup();
    }
}

void GraphPanel::assets(const EditorPanelUi& ui) {
    ImGui::TextUnformatted(caption("Open Shader Graph","開啟著色器圖"));
    const auto* prompt=caption("Select Shader Graph…","選取著色器圖…");
    ImGui::SetNextItemWidth(std::min(380*ui.dpi,ImGui::GetWindowViewport()->WorkSize.x*.75F));
    if (ImGui::BeginCombo("##graph-material",reference_.empty() ? prompt : reference_.c_str())) {
        if (choices_.empty()) ImGui::TextDisabled("%s",caption("No Shader Graph assets in this project.","專案中沒有著色器圖。"));
        for (std::size_t i=0;i<choices_.size();++i) {
            const auto& path=choices_[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(path.c_str(),path==reference_)) reference_=path;
            if (ImGui::IsItemVisible()) ui.observe("mg.path.option."+std::to_string(i));
            hint(path.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ui.observe("mg.path");
    hint(reference_.empty() ? prompt : reference_.c_str());
    if (ui::button(ui::tr("Open"),{Style::Default,false,reference_.empty() || doc().pending(),
                                   reference_.empty() ? prompt : caption("Open the selected graph.","開啟所選節點圖。")}) &&
        run("mg.open",{{"asset",reference_}})) {
        syncSource();
        ImGui::CloseCurrentPopup();
    }
    ui.observe("mg.open");
}

void GraphPanel::addNode(const EditorPanelUi& ui) {
    if (!doc().graph()) { ImGui::CloseCurrentPopup(); return; }
    for (const auto& type:types()) {
        if (type.output==Type::Surface) continue;
        if (ImGui::MenuItem(nodeTitle(type.name),ui::tr(label(type.output)))) {
            const auto added=doc().graph()->next;
            if (run("mg.add",{{"kind",type.name},{"revision",doc().revision()}})) {
                canvas_={};
                canvas_.selectedNode=added;
            }
        }
        ui.observe("mg.add."+type.name);
        hint(nodeHint(type.name));
    }
}
}
