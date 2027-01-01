#include "GraphPanel.hpp"
#include "editor/EditorSession.hpp"
#include "platform/PathSelection.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;

void GraphPanel::layerPicker(float width) {
    const char* title=caption("Layers","圖層");
    const auto current=root ? (w.layer ? layerName(*root,w.layer) : caption("Base Layer","基礎圖層")) : "";
    const auto label=width<150*ui.dpi || current.empty() ? std::string(title) : std::string(title)+"   "+current;
    const auto* help=root ? caption("Select the layer to edit.","選取要編輯的圖層。") :
                            caption("Open an Animator Controller first.","請先開啟動畫控制器。");
    ImGui::BeginDisabled(!root);
    bool open;
    if (width>0) {
        ImGui::SetNextItemWidth(width);
        open=ImGui::BeginCombo("##layers",label.c_str());
    } else open=ImGui::BeginMenu(title);
    if (open) {
        for (std::size_t i=0;i<layerCount(*root);++i) {
            const auto name=i ? layerName(*root,i) : caption("Base Layer","基礎圖層");
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(name.c_str(),i==w.layer)) w.selectLayer(i);
            observe("layer.pick."+std::to_string(i));
            hint(name.c_str());
            ImGui::PopID();
        }
        ImGui::Separator();
        const bool limit=layerCount(*root)>=8;
        if (ImGui::MenuItem(caption("Add Layer","新增圖層"),nullptr,false,!limit)) addLayer();
        observe("layer.pick.add");
        hint(limit ? caption("A controller supports up to eight layers.","控制器最多支援八個圖層。") :
                     caption("Add a new animation layer.","新增動畫圖層。"));
        if (width>0) ImGui::EndCombo();
        else ImGui::EndMenu();
    }
    observe("layers");
    hint(help);
    ImGui::EndDisabled();
}

void GraphPanel::toolbar() {
    const auto& context=session.context();
    const auto* target=context.selectedNode();
    const bool playing=root && doc.preview()->running;
    const auto* play=playing ? caption("Pause","暫停") : ui::tr("Play");
    const char* noGraph=root ? nullptr : caption("Open an Animator Controller first.","請先開啟動畫控制器。");
    const char* noProject=context.isProject() ? nullptr : ui::tr("Open a project first.");
    const char* cannotOpen=doc.dirty() ? caption("Save this controller or reload it first.","請先儲存或重新載入目前的控制器。") : noProject;
    const auto* playHint=playing ? caption("Pause the local animation preview.","暫停本機動畫預覽。") :
                                    caption("Play this controller without entering Play Mode.","在編輯模式下預覽此動畫控制器。");
    const auto* stepHint=caption("Advance the preview by one frame, then pause.","預覽前進一個影格後暫停。");
    const auto* resetHint=caption("Restore the initial states and parameter values.","還原起始狀態與參數值。");
    std::string_view action;
    if (ui::beginToolbarStrip("##animator-tools")) {
        const auto start=ImGui::GetCursorScreenPos();
        const float gap=ImGui::GetStyle().ItemSpacing.x;
        const float moreX=start.x+std::max(0.F,ImGui::GetContentRegionAvail().x-std::ceil(ImGui::GetFrameHeight()*1.2F));
        float remaining=moreX-start.x;
        bool used=false;
        const auto control=[&](const char* label,const char* key,const char* help,Style style) {
            const float required=ui::buttonWidth(label)+gap;
            if (required>remaining) return false;
            if (used) ImGui::SameLine();
            if (button(label,key,noGraph ? noGraph : help,style,!root)) action=key;
            used=true;
            remaining-=required;
            return true;
        };
        const bool showPlay=control(play,"play",playHint,Style::Primary);
        const bool showStep=control(ui::tr("Step"),"step",stepHint,Style::Toolbar);
        const bool showReset=control(ui::tr("Reset"),"reset",resetHint,Style::Toolbar);
        const float picker=std::min(210*ui.dpi,remaining-gap-1);
        const bool showLayers=picker>=ui::buttonWidth(caption("Layers","圖層"))+ImGui::GetFrameHeight();
        if (showLayers) {
            if (used) ui::toolbarSeparator();
            layerPicker(picker);
            used=true;
            if (root && w.layer<doc.preview()->clocks().size()) {
                const auto& clock=doc.preview()->clocks()[w.layer];
                const float room=moreX-ImGui::GetItemRectMax().x-2*gap;
                if (!clock.state.empty() && room>ImGui::CalcTextSize(clock.state.c_str()).x+130*ui.dpi) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s   %.2f s   %.0f%%",clock.state.c_str(),clock.time,clock.blend*100.);
                    hint(caption("Active state, elapsed time and blend weight.","作用中狀態、經過時間與混合權重。"));
                }
            }
        }
        if (used) ImGui::SameLine();
        ImGui::SetCursorScreenPos({moreX,start.y});
        ui::toolbarOverflowMenu("##animator-actions",[&] {
            const auto item=[&](const char* title,const char* key,const char* help,const char* reason=nullptr) {
                if (ImGui::MenuItem(title,nullptr,false,!reason)) action=key;
                observe(key);
                hint(reason ? reason : help);
            };
            if (!showPlay) item(play,"play",playHint,noGraph);
            if (!showStep) item(ui::tr("Step"),"step",stepHint,noGraph);
            if (!showReset) item(ui::tr("Reset"),"reset",resetHint,noGraph);
            if (!showLayers) layerPicker(0);
            if (!showLayers || !showReset) ImGui::Separator();
            item(caption("Open…","開啟…"),"source",caption("Choose a controller from the project.","選取專案中的動畫控制器。"),cannotOpen);
            item(caption("Scene Controller","場景控制器"),"bound",
                 caption("Open the selected Animator or the first one in this scene.","開啟所選物件或場景中第一個動畫控制器。"),cannotOpen);
            item(caption("Attach to Selected","掛載至所選物件"),"attach",
                 caption("Assign this controller to the selected model.","將控制器指定給所選模型。"),
                 cannotOpen ? cannotOpen : !doc.canAttach() ? caption("Open an unbound controller first.","請先開啟未綁定的控制器。") :
                 !target ? caption("Select a model with animation clips.","請選取含動畫片段的模型。") : nullptr);
            item(caption("New Controller","新增控制器"),"create",caption("Create and open a controller.","建立並開啟控制器。"),cannotOpen);
            const auto folder=caption("Folder for new controllers and exports\n","新控制器與匯出檔案的存放資料夾\n")+
                              (w.directory.empty() ? std::string(ui::tr("Assets")) : w.directory.u8string());
            item(caption("Folder…","資料夾…"),"folder",folder.c_str(),noProject);
            item(caption("Export Copy","匯出副本"),"copy",caption("Write a separate JSON file without changing the current asset.","另存獨立的 JSON 檔案，保留目前資產。"),noGraph);
            item(ui::tr("Reload"),"reload",caption("Read this controller again from disk.","從磁碟重新載入控制器。"),noGraph);
            ImGui::Separator();
            item(ui::tr("Undo"),"undo",caption("Undo the last edit.","復原上一步編輯。"),context.canUndo()?nullptr:caption("Nothing to undo.","沒有可復原的操作。"));
            item(ui::tr("Redo"),"redo",caption("Repeat the last undone edit.","重做上次復原的編輯。"),context.canRedo()?nullptr:caption("Nothing to redo.","沒有可重做的操作。"));
            ImGui::Separator();
            item(caption("Fit","適應視窗"),"fit",caption("Frame all states in this layer (F).","顯示此圖層的全部狀態（F）。"),noGraph);
            item(w.expanded ? caption("Dock","停靠") : ui::tr("Expand"),"expand",w.expanded ?
                 caption("Return to the docked panel.","返回停靠面板。") : caption("Expand Animator to show the full workspace.","展開動畫控制器工作區。"));

            // Keep tall menus on screen after their contents have been measured.
            const auto* popupWork = ImGui::GetWindowViewport();
            const auto popupPos = ImGui::GetWindowPos();
            const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
            const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
            if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
        },caption("More Animator actions","更多動畫控制器操作"));
        observe("overflow");
    }
    ui::endToolbarStrip();
    observe("toolbar");

    // Run commands after both scopes close. Dialogs then belong to the panel,
    // and changing the document cannot invalidate any open menu's references.
    try {
        if (action=="play") run("animator.preview",{{"action",playing?"pause":"play"}});
        else if (action=="step" || action=="reset") run("animator.preview",{{"action",std::string(action)}});
        else if (action=="expand") w.expanded=!w.expanded;
        else if (action=="fit") w.canvas.focus=ui::GraphFocus::FitAll;
        else if (action=="source") ImGui::OpenPopup("##controller-source");
        else if (action=="bound") {
            Json args=Json::object();
            if (target && context.componentData(target->id,"azure.animator").is_object()) args["node"]=target->id;
            run("animator.open",std::move(args));
        } else if (action=="attach" && target) run("animator.attach",{{"node",target->id},{"revision",revision}});
        else if (action=="create") create(false);
        else if (action=="folder") browse(true);
        else if (action=="copy") {
            const auto copy=doc.unusedFile(w.directory,true);
            if (run("animator.save",{{"copy",copy}})) {
                w.file=copy;
                session.log(caption("Exported controller copy to ","已匯出動畫控制器副本至 ")+copy);
            }
        } else if (action=="reload") {
            if (doc.dirty()) ImGui::OpenPopup("##discard-controller");
            else run("animator.open",{{"asset",doc.reference()},{"node",doc.node()}});
        } else if (action=="undo") run("history.undo");
        else if (action=="redo") run("history.redo");
    } catch (const std::exception& e) { w.error=e.what(); }

    if (ImGui::BeginPopup("##controller-source")) {
        source();
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##discard-controller")) {
        ImGui::TextUnformatted(caption("Discard unsaved changes and reload this controller?","放棄未儲存的變更並重新載入此控制器？"));
        if (button(caption("Discard and Reload","放棄並重新載入"),"discard",
                   caption("Replace the draft with the saved file.","以已儲存的檔案取代草稿。"),Style::Danger)) {
            run("animator.open",{{"asset",doc.reference()},{"node",doc.node()},{"discard",true}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button(ui::tr("Cancel"),"keep",caption("Keep editing this draft.","繼續編輯草稿。"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

bool GraphPanel::browse(bool folder) {
    PathSelectionRequest request;
    request.title=folder ? caption("Choose a folder for new controllers and exports","選擇新控制器與匯出檔案的資料夾") :
                           caption("Open Animator Controller","開啟動畫控制器");
    request.directory=folder;
    request.initialDirectory=w.directory.empty() ? session.context().project().file.parent_path() : w.directory;
    if (!folder) request.extensions={".azureanim",".json"};
    const auto selected=choosePath(request);
    if (selected.cancelled) return false;
    if (!selected.diagnostic.empty()) { w.error=selected.diagnostic; return false; }
    if (folder) {
        doc.unusedFile(selected.path,false);
        w.directory=selected.path;
    } else w.file=doc.selectedFile(selected.path);
    w.error.clear();
    return true;
}

void GraphPanel::source() {
    ImGui::TextUnformatted(caption("Open Animator Controller","開啟動畫控制器"));
    ImGui::SetNextItemWidth(std::min(380*ui.dpi,ImGui::GetWindowViewport()->WorkSize.x*.75F));
    const char* choose=caption("Select Animator Controller…","選取動畫控制器…");
    if (ImGui::BeginCombo("##controller",w.file.empty() ? choose : w.file.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            try { w.files=doc.assetChoices(); }
            catch (const std::exception& e) { w.files.clear(); w.error=e.what(); }
        }
        if (w.files.empty()) ImGui::TextDisabled("%s",caption("No controllers found. Browse the project or create one.","找不到控制器，請瀏覽專案或建立控制器。"));
        for (std::size_t i=0; i<w.files.size(); ++i) {
            const auto& file=w.files[i];
            if (ImGui::Selectable(file.c_str(),file==w.file)) { w.file=file; w.error.clear(); }
            if (ImGui::IsItemVisible()) observe("file.option."+std::to_string(i));
            hint(file.c_str());
        }
        ImGui::EndCombo();
    }
    observe("file");
    hint(w.file.empty() ? choose : w.file.c_str());
    try {
        if (button(caption("Browse…","瀏覽…"),"browse",caption("Browse controller files in this project.","瀏覽專案中的控制器檔案。"))) browse(false);
        ImGui::SameLine();
        if (button(ui::tr("Open"),"open",w.file.empty() ? choose : caption("Open the selected controller.","開啟選取的控制器。"),Style::Default,w.file.empty()) &&
            run("animator.open",{{"asset",w.file}})) ImGui::CloseCurrentPopup();
    } catch (const std::exception& e) { w.error=e.what(); }
}
}
