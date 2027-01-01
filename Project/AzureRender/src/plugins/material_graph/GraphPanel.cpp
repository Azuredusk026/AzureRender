#include "GraphPanel.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "platform/PathSelection.hpp"
#include "ui/Containers.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender::material_graph {
namespace {
using Style=ui::ButtonVariant;
}

bool GraphPanel::run(const std::string& command,Json args,const std::string& merge) {
    const auto result=session_.edit(command,std::move(args),merge);
    if (result) error_.clear();
    else error_=result.diagnostics.empty() ? ui::tr("Operation failed.") :
        result.diagnostics.front().value("message",ui::tr("Operation failed."));
    return bool(result);
}

void GraphPanel::syncSource() {
    // A double-click can replace the document independently of this panel.
    openVersion_=doc().openVersion();
    reference_=doc().source().displayPath();
    canvas_={};
    if (doc().graph()) canvas_.selectedNode=doc().graph()->nodes.front().id;
    camerasTab_=false;
    nodeFilter_.clear();
    error_.clear();
}

void GraphPanel::draw(PanelContext& context) {
    const auto& ui=context.ui();
    ImGui::SetNextWindowSize({1120*ui.dpi,490*ui.dpi},ImGuiCond_FirstUseEver);
    ui::WindowScope window(ui::tr("Shader Graph###material-graph"),session_.workspace().open("material-graph"));
    if (!window) return;
    const auto& c=session_.context();
    if (document_!=c.documentId()) {
        document_=c.documentId();
        expanded_=false;
        directory_.clear();
        choices_.clear();
        slot_.clear(); owner_.clear();
        syncSource();
    } else if (openVersion_!=doc().openVersion()) syncSource();
    const bool expanded=expanded_;
    if (expanded) {
        const auto* view=ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({view->WorkPos.x+18*ui.dpi,view->WorkPos.y+72*ui.dpi});
        ImGui::SetNextWindowSize({view->WorkSize.x-36*ui.dpi,view->WorkSize.y-90*ui.dpi});
        ImGui::SetNextWindowBgAlpha(1.F);
        ui::WindowScope desk(ui::tr("Shader Graph###material-graph-workspace"),&expanded_,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) contents(ui);
    } else contents(ui);
    if (expanded!=expanded_) canvas_.focus=ui::GraphFocus::FitAll;
}

void GraphPanel::binding(const EditorPanelUi& ui) {
    const auto& source=doc().source();
    const auto* target=session_.context().selectedNode();
    std::string name;
    if (target && !target->resourceId.empty()) name=target->name.empty() ? target->id : target->name;
    const auto pos=ImGui::GetCursorScreenPos();
    const auto barWidth=ImGui::GetContentRegionAvail().x;
    const auto action=ui::assetBindingBar({source.displayPath(),name,doc().pending()});
    ui.observe("mg.binding.save");
    if (ui.observeRect) ui.observeRect("mg.binding",{pos.x,pos.y,barWidth,ImGui::GetFrameHeight()});
    if (action==ui::AssetBindingAction::Save) run("mg.save");
    if (action==ui::AssetBindingAction::SelectObject && target) run("node.select",{{"id",target->id}});
    if (action==ui::AssetBindingAction::Ping && run("reference.reveal",{{"kind","asset"},{"id",source.displayAsset()}})) {
        asset_editor::focus(session_,"assets");
        expanded_=false;
    }
}

void GraphPanel::createGraph() {
    const auto destination=Source::unusedFile(session_.context(),directory_,true);
    if (run("mg.create",{{"destination",destination}}) && run("mg.open",{{"asset",destination}})) syncSource();
}

void GraphPanel::empty(const EditorPanelUi& ui) {
    const auto& context=session_.context();
    const auto pos=ImGui::GetCursorScreenPos();
    const auto size=ImGui::GetContentRegionAvail();
    if (ui.observeRect) ui.observeRect("mg.empty",{pos.x,pos.y,size.x,size.y});
    const bool locked=!context.isProject();
    const auto* reason=locked ? ui::tr("Open a project first.") : "";
    const auto action=ui::emptyStateCard({ui::tr("Shader Graph"),
        ui::tr("Create a graph to build a material, or open one from the Project window."),
        ui::tr("Create Shader Graph"),ui::tr("Open Existing…"),locked,locked,reason,reason});
    if (action==ui::EmptyStateAction::Primary) createGraph();
    if (action==ui::EmptyStateAction::Secondary) {
        choices_=Source::choices(context);
        ImGui::OpenPopup("##open-graph");
    }
    if (ImGui::BeginPopup("##open-graph")) {
        if (choices_.empty()) ImGui::TextDisabled("%s",ui::tr("No Shader Graph assets in this project."));
        for (std::size_t i=0;i<choices_.size();++i) {
            if (ImGui::Selectable(choices_[i].c_str()) && run("mg.open",{{"asset",choices_[i]}})) syncSource();
            ui.observe("mg.existing."+std::to_string(i));
        }
        ImGui::EndPopup();
    }
}

void GraphPanel::contents(const EditorPanelUi& ui) {
    ImGui::BeginDisabled(session_.playing() || session_.building());
    try { binding(ui); }
    catch (const std::exception& e) { error_=e.what(); }
    const bool showGraph=!camerasTab_ && doc().graph();
    const bool wide=ImGui::GetContentRegionAvail().x>1000*ui.dpi &&
        ImGui::BeginTable("##material-workbench",showGraph?4:2,ImGuiTableFlags_BordersInnerV);
    if (wide) {
        ImGui::TableSetupColumn(ui::tr("Graph asset"),ImGuiTableColumnFlags_WidthFixed,296*ui.dpi);
        ImGui::TableSetupColumn(ui::tr("Graph"),ImGuiTableColumnFlags_WidthStretch);
        if (showGraph) {
            ImGui::TableSetupColumn(ui::tr("Properties"),ImGuiTableColumnFlags_WidthFixed,237*ui.dpi);
            ImGui::TableSetupColumn(ui::tr("Preview"),ImGuiTableColumnFlags_WidthFixed,142*ui.dpi);
        }
        ImGui::TableNextColumn();
    }
    const bool camera=camerasTab_;
    try {
        toolbar(ui);
        if (wide) ImGui::TableNextColumn();
        if (camera==camerasTab_) {
            if (camera) cameras_.panel(session_,ui);
            else if (!doc().graph()) empty(ui);
            else if (showGraph) {
                diagram(ui,wide);
                if (wide) ImGui::TableNextColumn();
                properties(ui);
                if (wide) ImGui::TableNextColumn();
                preview(ui);
            }
        }
    } catch (const std::exception& e) { error_=e.what(); }
    if (wide) ImGui::EndTable();
    ImGui::EndDisabled();
}

void GraphPanel::assets(const EditorPanelUi& ui) {
    const auto& context=session_.context();
    if (!context.isProject()) { ImGui::TextDisabled("%s",ui::tr("Open a project first.")); return; }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##graph-material",reference_.empty() ? ui::tr("Select Shader Graph…") : reference_.c_str())) {
        if (ImGui::IsWindowAppearing()) choices_=Source::choices(context);
        if (choices_.empty()) ImGui::TextDisabled("%s",ui::tr("No Shader Graph assets in this project."));
        for (std::size_t i=0;i<choices_.size();++i) {
            const auto& path=choices_[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(path.c_str(),path==reference_)) reference_=path;
            if (ImGui::IsItemVisible()) ui.observe("mg.path.option."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ui.observe("mg.path");
    if (ImGui::IsItemHovered() && !reference_.empty()) ImGui::SetTooltip("%s",reference_.c_str());
    if (ui::button(ui::tr("New"),{Style::Toolbar,false,doc().pending()})) createGraph();
    ui.observe("mg.new");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Open")));
    if (ui::button(ui::tr("Open"),{Style::Toolbar,false,reference_.empty() || doc().pending()}) &&
        run("mg.open",{{"asset",reference_}})) syncSource();
    ui.observe("mg.open");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Choose Folder…")));
    if (ui::button(ui::tr("Choose Folder…"),{Style::Toolbar})) {
        PathSelectionRequest request;
        request.title=ui::tr("Choose a folder for Shader Graph assets");
        request.directory=true;
        request.initialDirectory=directory_.empty() ? context.project().file.parent_path() : directory_;
        const auto choice=choosePath(request);
        if (!choice.cancelled) {
            if (!choice.diagnostic.empty()) error_=choice.diagnostic;
            else {
                Source::unusedFile(context,choice.path);
                directory_=choice.path;
                error_.clear();
            }
        }
    }
    ui.observe("mg.folder");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(ui::tr("Create Shader Graph assets in %s"),
                                                directory_.empty() ? ui::tr("Assets") : directory_.u8string().c_str());
}

void GraphPanel::toolbar(const EditorPanelUi& ui) {
    const auto& c=session_.context();
    const auto button=[&](const char* label,const std::string& key,bool disabled=false,bool active=false) {
        const auto hit=ui::button(ui::tr(label),{Style::Toolbar,active,disabled});
        ui.observe("mg."+key);
        return hit;
    };
    const auto next=[](const char* label){ui::nextToolbarItem(ui::buttonWidth(ui::tr(label)));};
    if (button("Graph","graph",false,!camerasTab_)) camerasTab_=false;
    next("Camera Stack");
    if (button("Camera Stack","cameras",false,camerasTab_)) camerasTab_=true;
    const auto* expand=expanded_ ? "Restore" : "Expand";
    next(expand);
    if (button(expand,"expand")) expanded_=!expanded_;
    next("Undo");
    if (button("Undo","undo",!c.canUndo())) {run("history.undo");canvas_.focus=ui::GraphFocus::FitAll;}
    next("Redo");
    if (button("Redo","redo",!c.canRedo())) {run("history.redo");canvas_.focus=ui::GraphFocus::FitAll;}
    if (camerasTab_) {
        next("Save Scene");
        if (button("Save Scene","save-scene")) run("document.save");
        ImGui::TextWrapped("%s",ui::tr("Select a local volume. Drag blue handles to resize or orange handles to blend. Esc cancels."));
        if (const auto* n=c.selectedNode()) if (auto v=volumeAt(c,n->id);v && v->shape!=Volume::Shape::Global) {
            ImGui::SetNextItemWidth(-82*ui.dpi);
            if (ImGui::DragFloat(ui::tr("Blend Distance"),&v->blendDistance,.01F,0,100000,"%.2f m",ImGuiSliderFlags_AlwaysClamp))
                run("mg.volume",{{"node",n->id},{"blendDistance",v->blendDistance}},"mg.blend");
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        }
    } else {
        if (doc().graph()) {
            next("Apply");
            if (button("Apply","save")) run("mg.save");
        }
        assets(ui);
        if (const auto* graph=doc().graph()) {
            bindSlot(ui);
            if (button("+ Node","add")) ImGui::OpenPopup("##add");
            next("Frame All");
            if (button("Frame All","fit")) canvas_.focus=ui::GraphFocus::FitAll;
            next("Disconnect");
            if (button("Disconnect","disconnect",canvas_.selectedEdge>=graph->wires.size())) {
                disconnect(*graph,canvas_.selectedEdge);
                return;
            }
            next("Delete");
            const auto id=canvas_.selectedNode;
            const bool remove=std::any_of(graph->nodes.begin(),graph->nodes.end(),[&](const auto& n) {
                return n.id==id && n.type().output!=Type::Surface;
            });
            if (button("Delete","remove",!remove)) {
                if (run("mg.remove",{{"node",id}})) canvas_={};
                return;
            }
            if (ImGui::BeginPopup("##add")) {
                for (const auto& type:types()) {
                    if (type.output==Type::Surface) continue;
                    if (ImGui::MenuItem(ui::tr(type.name.c_str()),ui::tr(label(type.output)))) {
                        const auto added=graph->next;
                        if (run("mg.add",{{"kind",type.name}})) { canvas_={};canvas_.selectedNode=added; }
                    }
                    ui.observe("mg.add."+type.name);
                }
                ImGui::EndPopup();
            }
        }
    }
    if (!error_.empty() || !doc().error.empty()) ui::resultMessage(error_.empty()?doc().error:error_,true);
    else if (!camerasTab_ && doc().graph()) ImGui::TextDisabled("%s",ui::tr("Right-click to create a node."));
}

void GraphPanel::bindSlot(const EditorPanelUi& ui) {
    const auto& c=session_.context();
    const auto* node=c.selectedNode();
    if (!node || node->resourceId.empty()) { ImGui::TextDisabled("%s",ui::tr("Select a model to assign a material.")); return; }
    const auto owner=node->id+"/"+node->resourceId;
    const auto slots=[&]{return MaterialEditingService::slots(c,node->id).at("slots");};
    if (owner_!=owner) {
        const auto list=slots();
        slot_=list.empty()?"":list.at(0).at("id").get<std::string>();
        owner_=owner;
    }
    ImGui::SetNextItemWidth(-77*ui.dpi);
    if (ImGui::BeginCombo("##slot",slot_.c_str())) {
        const auto list=slots();
        for (const auto& item:list) {
            const auto id=item.at("id").get<std::string>();
            if (ImGui::Selectable(id.c_str(),id==slot_)) slot_=id;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ui::button(ui::tr("Assign"),{Style::Primary,false,slot_.empty()}))
        run("material.assign",{{"nodes",{node->id}},{"slotId",slot_},{"material",doc().source().asset}});
    ui.observe("mg.assign");
}

void GraphPanel::preview(const EditorPanelUi& ui) {
    if (!doc().graph()) return;
    const auto& api=session_.developerServices();
    if (!api.image || !api.report) return;
    const float size=std::min(ImGui::GetContentRegionAvail().x,124*ui.dpi);
    const auto handle=session_.assetThumbnail(doc().source().asset);
    const auto texture=textures_.sample(api,handle);
    if (texture) {
        ImGui::Image(texture,{size,size});
        if ((ImGui::GetFrameCount()%3)==0) api.operation("preview.request",{{"handle",handle}});
    } else {
        ImGui::TextDisabled("%s",ui::tr("Loading preview…"));
    }
    ui.observe("mg.sphere");
    const auto info=doc().describe();
    const auto report=api.report();
    const bool live=info.at("shaderProfile").get<bool>() && report.value("shaderAvailable",false);
    const auto state=live ? report.value("shaderState","") : std::string(ui::tr("Static Material"));
    const auto hint=ui::tr(session_.playing() ? "Live Preview" : "Play to animate");
    ImGui::TextDisabled("%s",doc().pending()?ui::tr("Compiling…"):state=="Idle"?hint:state.c_str());
    if (info.at("shaderDiagnostic")!="") ui::resultMessage(info.at("shaderDiagnostic").get<std::string>(),true);
    else if (state=="Error") ui::resultMessage(report.value("shaderDiagnostic",""),true);
}
}
