#include "GraphPanel.hpp"
#include "platform/PathSelection.hpp"
#include "ui/Containers.hpp"

namespace azurerender::material_graph {
namespace {
using Style=ui::ButtonVariant;
}

bool GraphPanel::run(const std::string& command,Json args,const std::string& merge) {
    const auto result=session_.edit(command,std::move(args),merge);
    if (result) error_.clear();
    else error_=result.diagnostics.empty() ? "操作失败。" : result.diagnostics.front().value("message","操作失败。");
    return bool(result);
}

void GraphPanel::draw(PanelContext& context) {
    const auto& ui=context.ui();
    ImGui::SetNextWindowSize({1120*ui.dpi,490*ui.dpi},ImGuiCond_FirstUseEver);
    ui::WindowScope window("Material Graph###material-graph",session_.workspace().open("material-graph"));
    if (!window) return;
    const auto& c=session_.context();
    if (document_!=c.documentId()) {
        document_=c.documentId();
        expanded_=false;
        reference_=doc().source().reference;
        directory_.clear();
        choices_.clear();
        canvas_={};
        slot_.clear(); owner_.clear(); error_.clear();
    }
    const bool expanded=expanded_;
    if (expanded) {
        const auto* view=ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({view->WorkPos.x+18*ui.dpi,view->WorkPos.y+72*ui.dpi});
        ImGui::SetNextWindowSize({view->WorkSize.x-36*ui.dpi,view->WorkSize.y-90*ui.dpi});
        ImGui::SetNextWindowBgAlpha(1.F);
        ui::WindowScope desk("Material Graph###material-graph-workspace",&expanded_,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) contents(ui);
    } else contents(ui);
    if (expanded!=expanded_) canvas_.focus=ui::GraphFocus::FitAll;
}

void GraphPanel::contents(const EditorPanelUi& ui) {
    ImGui::BeginDisabled(session_.playing() || session_.building());
    const bool wide=ImGui::GetContentRegionAvail().x>1000*ui.dpi &&
        ImGui::BeginTable("##material-workbench",camerasTab_?2:4,ImGuiTableFlags_BordersInnerV);
    if (wide) {
        ImGui::TableSetupColumn("图资产",ImGuiTableColumnFlags_WidthFixed,296*ui.dpi);
        ImGui::TableSetupColumn("图",ImGuiTableColumnFlags_WidthStretch);
        if (!camerasTab_) {
            ImGui::TableSetupColumn("属性",ImGuiTableColumnFlags_WidthFixed,237*ui.dpi);
            ImGui::TableSetupColumn("预览",ImGuiTableColumnFlags_WidthFixed,142*ui.dpi);
        }
        ImGui::TableNextColumn();
    }
    const bool camera=camerasTab_;
    try {
        toolbar(ui);
        if (wide) ImGui::TableNextColumn();
        if (camera==camerasTab_) {
            if (camera) cameras_.panel(session_,ui);
            else {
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
    if (!context.isProject()) { ImGui::TextDisabled("请先打开工程"); return; }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##graph-material",reference_.empty() ? "选择图材质…" : reference_.c_str())) {
        if (ImGui::IsWindowAppearing()) choices_=Source::choices(context);
        if (choices_.empty()) ImGui::TextDisabled("尚无图材质，请先新建");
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
    const auto choose=[&](bool create) {
        const auto path=create ? Source::unusedFile(context,directory_) : reference_;
        if (run("mg.open",{{"asset",path},{"create",create}})) {
            reference_=doc().source().reference;
            canvas_={};
            canvas_.selectedNode=doc().graph()->nodes.front().id;
        }
    };
    if (ui::button("新建",{Style::Toolbar,false,doc().pending()})) choose(true);
    ui.observe("mg.new");
    ui::nextToolbarItem(ui::buttonWidth("打开"));
    if (ui::button("打开",{Style::Toolbar,false,reference_.empty() || doc().pending()})) choose(false);
    ui.observe("mg.open");
    ui::nextToolbarItem(ui::buttonWidth("选择目录…"));
    if (ui::button("选择目录…",{Style::Toolbar})) {
        PathSelectionRequest request;
        request.title="选择图材质的保存目录";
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
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("新材质保存在 %s，自动避开已有文件",
                                                directory_.empty() ? "工程资源目录" : directory_.u8string().c_str());
}

void GraphPanel::toolbar(const EditorPanelUi& ui) {
    const auto& c=session_.context();
    const auto button=[&](const char* label,const std::string& key,bool disabled=false,bool active=false) {
        const auto hit=ui::button(label,{Style::Toolbar,active,disabled});
        ui.observe("mg."+key);
        return hit;
    };
    if (button("材质图","graph",false,!camerasTab_)) camerasTab_=false;
    ImGui::SameLine();
    if (button("相机栈","cameras",false,camerasTab_)) camerasTab_=true;
    ImGui::SameLine();
    if (button(expanded_ ? "还原" : "展开","expand")) expanded_=!expanded_;
    ImGui::SameLine();
    if (button("撤销","undo",!c.canUndo())) {run("history.undo");canvas_.focus=ui::GraphFocus::FitAll;}
    ImGui::SameLine();
    if (button("重做","redo",!c.canRedo())) {run("history.redo");canvas_.focus=ui::GraphFocus::FitAll;}
    ui::nextToolbarItem(ui::buttonWidth(camerasTab_ ? "保存关卡" : "应用 *"));
    if (camerasTab_) {
        if (button("保存关卡","save-scene")) run("document.save");
        ImGui::TextWrapped("选中局部后处理体积。拖动蓝点调整范围，拖动橙点调整混合距离。Esc 取消。");
        if (const auto* n=c.selectedNode()) if (auto v=volumeAt(c,n->id);v && v->shape!=Volume::Shape::Global) {
            ImGui::SetNextItemWidth(-82*ui.dpi);
            if (ImGui::DragFloat("混合距离",&v->blendDistance,.01F,0,100000,"%.2f m",ImGuiSliderFlags_AlwaysClamp))
                run("mg.volume",{{"node",n->id},{"blendDistance",v->blendDistance}},"mg.blend");
            if (ImGui::IsItemDeactivatedAfterEdit()) session_.edits().endContinuousEdit();
        }
    } else {
        if (button(doc().pending()?"应用 *":"保存","save",!doc().graph())) run("mg.save");
        assets(ui);
        if (const auto* graph=doc().graph()) {
            bindSlot(ui);
            if (button("+ 节点","add")) ImGui::OpenPopup("##add");
            ImGui::SameLine();
            if (button("适配","fit")) canvas_.focus=ui::GraphFocus::FitAll;
            ImGui::SameLine();
            if (button("断线","disconnect",canvas_.selectedEdge>=graph->wires.size())) {
                disconnect(*graph,canvas_.selectedEdge);
                return;
            }
            ImGui::SameLine();
            const auto id=canvas_.selectedNode;
            const bool remove=std::any_of(graph->nodes.begin(),graph->nodes.end(),[&](const auto& n) {
                return n.id==id && n.type().output!=Type::Surface;
            });
            if (button("删除","remove",!remove)) {
                if (run("mg.remove",{{"node",id}})) canvas_={};
                return;
            }
            if (ImGui::BeginPopup("##add")) {
                for (const auto& type:types()) {
                    if (type.output==Type::Surface) continue;
                    if (ImGui::MenuItem(type.name.c_str(),label(type.output))) {
                        const auto next=graph->next;
                        if (run("mg.add",{{"kind",type.name}})) { canvas_={};canvas_.selectedNode=next; }
                    }
                    ui.observe("mg.add."+type.name);
                }
                ImGui::EndPopup();
            }
        }
    }
    if (!error_.empty() || !doc().error.empty()) ui::resultMessage(error_.empty()?doc().error:error_,true);
    else if (!camerasTab_ && doc().graph()) ImGui::TextDisabled("拖动端口连线   Alt + 点击断线   滚轮缩放");
}

void GraphPanel::bindSlot(const EditorPanelUi& ui) {
    const auto& c=session_.context();
    const auto* node=c.selectedNode();
    if (!node || node->resourceId.empty()) { ImGui::TextDisabled("选择场景模型以绑定材质槽。"); return; }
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
    if (ui::button("绑定材质",{Style::Primary,false,slot_.empty()}))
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
        ImGui::TextDisabled("准备预览球…");
    }
    ui.observe("mg.sphere");
    const auto info=doc().describe();
    const auto report=api.report();
    const bool live=info.at("shaderProfile").get<bool>() && report.value("shaderAvailable",false);
    const auto state=live ? report.value("shaderState","") : std::string("静态材质");
    const auto hint=session_.playing() ? "实时着色" : "点击模拟预览流动";
    ImGui::TextDisabled("%s",doc().pending()?"编译材质…":state=="Idle"?hint:state.c_str());
    if (info.at("shaderDiagnostic")!="") ui::resultMessage(info.at("shaderDiagnostic").get<std::string>(),true);
    else if (state=="Error") ui::resultMessage(report.value("shaderDiagnostic",""),true);
}
}
