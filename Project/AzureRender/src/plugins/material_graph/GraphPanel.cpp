#include "GraphPanel.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "ui/Containers.hpp"
#include <algorithm>

namespace azurerender::material_graph {
namespace {
using Style=ui::ButtonVariant;
}

bool GraphPanel::run(const std::string& command,Json args,const std::string& merge) {
    const auto result=session_.edit(command,std::move(args),merge);
    if (result) error_.clear();
    else error_=result.diagnostics.empty() ? caption("Operation failed.","操作失敗。") :
        result.diagnostics.front().value("message",caption("Operation failed.","操作失敗。"));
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
        slot_.clear(); slotName_.clear(); owner_.clear();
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
    const auto& context=session_.context();
    const auto* target=context.selectedNode();
    // A selected model is only a candidate until one of its slots uses the material.
    const auto usesMaterial=[&](const auto& node) {
        return std::any_of(node.materialSlots.begin(),node.materialSlots.end(),
                           [&](const auto& slot) { return slot.second==source.asset; });
    };
    if (source.asset.empty()) target=nullptr;
    else if (!target || !usesMaterial(*target)) {
        const auto& nodes=context.scene().nodes;
        const auto first=std::find_if(nodes.begin(),nodes.end(),usesMaterial);
        target=first==nodes.end() ? nullptr : &*first;
    }
    const auto name=target ? (target->name.empty() ? target->id : target->name) : "";
    ImGui::BeginGroup();
    const auto action=ui::assetBindingBar({source.displayPath(),name,doc().pending()});
    ui.observe("mg.binding.save");
    ImGui::EndGroup();
    ui.observe("mg.binding");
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
        caption("Create a graph to build a material, or open one from the Project window.","建立節點圖以製作材質，或開啟專案中已有的節點圖。"),
        caption("Create Shader Graph","建立著色器圖"),caption("Open Existing…","開啟現有節點圖…"),locked,locked,
        locked ? reason : caption("Create a graph and its material in the project.","在專案中建立節點圖與材質。"),
        locked ? reason : caption("Browse this project's Shader Graph assets.","瀏覽專案中的著色器圖資產。")});
    if (action==ui::EmptyStateAction::Primary) createGraph();
    if (action==ui::EmptyStateAction::Secondary) {
        choices_=Source::choices(context);
        ImGui::OpenPopup("##open-graph");
    }
    if (ImGui::BeginPopup("##open-graph")) {
        if (choices_.empty()) ImGui::TextDisabled("%s",caption("No Shader Graph assets in this project.","專案中沒有著色器圖。"));
        for (std::size_t i=0;i<choices_.size();++i) {
            if (ImGui::Selectable(choices_[i].c_str()) && run("mg.open",{{"asset",choices_[i]}})) syncSource();
            ui.observe("mg.existing."+std::to_string(i));
            hint(choices_[i].c_str());
        }
        ImGui::EndPopup();
    }
}

void GraphPanel::contents(const EditorPanelUi& ui) {
    ImGui::BeginDisabled(session_.playing() || session_.building());
    try {
        binding(ui);
        toolbar(ui);
        if (camerasTab_ || !doc().graph()) ui::resultMessage(error_.empty()?doc().error:error_,true);
        if (camerasTab_) cameras(ui);
        else if (!doc().graph()) empty(ui);
        else {
            const auto space=ImGui::GetContentRegionAvail();
            const bool wide=space.x>=620*ui.dpi;
            const float inspectorWidth=wide ? std::clamp(space.x*.31F,286*ui.dpi,390*ui.dpi) : 0.F;
            if (wide) {
                ui::ChildScope center("##graph-canvas",{-inspectorWidth-ImGui::GetStyle().ItemSpacing.x,0});
                if (center) diagram(ui,true);
            } else diagram(ui,false);
            if (wide) ImGui::SameLine();
            ui::ChildScope details("##graph-inspector",{0,0},ImGuiChildFlags_Borders);
            if (details) inspector(ui);
        }
    } catch (const std::exception& e) { error_=e.what(); }
    ImGui::EndDisabled();
}

void GraphPanel::inspector(const EditorPanelUi& ui) {
    ImGui::SeparatorText(caption("Material","材質"));
    const float available=ImGui::GetContentRegionAvail().x;
    const bool horizontal=available>=245*ui.dpi;
    if (horizontal && ImGui::BeginTable("##material",2,ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::TableSetupColumn("##preview",ImGuiTableColumnFlags_WidthFixed,std::clamp(available*.35F,90*ui.dpi,124*ui.dpi));
        ImGui::TableSetupColumn("##assignment",ImGuiTableColumnFlags_WidthStretch);
        try {
            ImGui::TableNextColumn();
            preview(ui);
            ImGui::TableNextColumn();
            bindSlot(ui);
        } catch (const std::exception& e) { error_=e.what(); }
        ImGui::EndTable();
    } else {
        preview(ui);
        bindSlot(ui);
    }
    ui::resultMessage(error_.empty()?doc().error:error_,true);
    ImGui::Spacing();
    ImGui::SeparatorText(caption("Node Properties","節點屬性"));
    properties(ui);
}

void GraphPanel::cameras(const EditorPanelUi& ui) {
    const auto& context=session_.context();
    cameras_.panel(session_,ui);
    ImGui::SeparatorText(caption("Local Volume","局部體積"));
    ImGui::TextWrapped("%s",caption("Select a local volume. Drag blue handles to resize or orange handles to blend. Esc cancels.",
                                   "選取局部體積。拖曳藍色控制點調整大小，橙色控制點調整混合距離。按 Esc 取消。"));
    if (const auto* n=context.selectedNode()) if (auto v=volumeAt(context,n->id);v && v->shape!=Volume::Shape::Global) {
        ui::propertyRow(ui::tr("Blend Distance"),ui::UiMetrics::fromScale(ui.dpi),[&] {
            if (ImGui::DragFloat("##blend",&v->blendDistance,.01F,0,100000,"%.2f m",ImGuiSliderFlags_AlwaysClamp))
                run("mg.volume",{{"node",n->id},{"blendDistance",v->blendDistance}},"mg.blend");
            ui.observe("mg.volume.blend");
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        });
    }
}

void GraphPanel::bindSlot(const EditorPanelUi& ui) {
    const auto& c=session_.context();
    const auto* node=c.selectedNode();
    if (!node || node->resourceId.empty()) {
        ImGui::TextWrapped("%s",caption("Select a model to assign a material.","選取模型以指定材質。"));
        return;
    }
    const auto owner=node->id+"/"+node->resourceId;
    const auto slots=[&]{return MaterialEditingService::slots(c,node->id).at("slots");};
    const auto choose=[&](const Json& item,std::size_t index) {
        slot_=item.at("id").get<std::string>();
        slotName_=item.value("name","");
        if (slotName_.empty()) slotName_=caption("Slot ","材質槽 ")+std::to_string(index+1);
    };
    if (owner_!=owner) {
        const auto list=slots();
        if (list.empty()) { slot_.clear(); slotName_.clear(); }
        else choose(list.at(0),0);
        owner_=owner;
    }
    if (ImGui::BeginTable("##slot-properties",2,ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_NoSavedSettings)) {
        const auto* model=caption("Model","模型");
        const auto* slot=caption("Slot","材質槽");
        const float labelWidth=std::max(ImGui::CalcTextSize(model).x,ImGui::CalcTextSize(slot).x);
        ImGui::TableSetupColumn("##title",ImGuiTableColumnFlags_WidthFixed,labelWidth);
        ImGui::TableSetupColumn("##value",ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s",model);
        ImGui::TableNextColumn();
        const auto& name=node->name.empty()?node->id:node->name;
        ImGui::TextUnformatted(name.c_str());
        hint(name.c_str());
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s",slot);
        ui.observe("mg.slot.label");
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##slot",slotName_.c_str())) {
            try {
                const auto list=slots();
                for (std::size_t i=0;i<list.size();++i) {
                    const auto& item=list.at(i);
                    const auto id=item.at("id").get<std::string>();
                    const auto label=item.value("name","");
                    const auto title=std::to_string(i+1)+(label.empty()?"":"   "+label);
                    if (ImGui::Selectable(title.c_str(),id==slot_)) choose(item,i);
                    hint(title.c_str());
                }
            } catch (const std::exception& e) { error_=e.what(); }
            ImGui::EndCombo();
        }
        ui.observe("mg.slot");
        hint(slot_.empty() ? caption("No material slots available.","沒有可用的材質槽。") : slotName_.c_str());
        ImGui::EndTable();
    }
    const auto assigned=node->materialSlots.find(slot_);
    const bool bound=assigned!=node->materialSlots.end() && assigned->second==doc().source().asset;
    const auto* tip=slot_.empty() ? caption("Select a model with a material slot.","請選取具有材質槽的模型。") :
                    bound ? caption("This slot already uses the material.","此材質槽已使用該材質。") :
                            caption("Apply this material to the selected slot.","將材質指定給所選材質槽。");
    if (ui::button(bound ? caption("Assigned","已指定") : caption("Assign","指定"),{Style::Default,false,slot_.empty() || bound,tip}))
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
        ui::previewPlaceholder(caption("Loading…","載入中…"),{size,size});
    }
    ui.observe("mg.sphere");
    const auto info=doc().describe();
    const auto report=api.report();
    const bool live=info.at("shaderProfile").get<bool>() && report.value("shaderAvailable",false);
    const auto state=live ? report.value("shaderState","") : std::string(caption("Static","靜態材質"));
    const auto* status=session_.playing() ? caption("Live Preview","即時預覽") : caption("Play to animate","播放以預覽動畫");
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("%s",doc().pending()?caption("Compiling…","編譯中…"):state=="Idle"?status:state.c_str());
    ImGui::PopTextWrapPos();
    if (info.at("shaderDiagnostic")!="") ui::resultMessage(info.at("shaderDiagnostic").get<std::string>(),true);
    else if (state=="Error") ui::resultMessage(report.value("shaderDiagnostic",""),true);
}
}
