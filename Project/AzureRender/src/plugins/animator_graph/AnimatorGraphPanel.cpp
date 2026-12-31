#include "GraphPanel.hpp"
#include "editor/EditorSession.hpp"
#include "platform/PathSelection.hpp"
#include "ui/Containers.hpp"
#include <algorithm>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
class Panel final : public IEditorPanel {
public:
    explicit Panel(EditorSession& session) : session_(session) {}
    std::string_view id() const noexcept override { return "animator-graph"; }
    std::string_view title() const noexcept override { return "Animator Graph"; }

    void draw(PanelContext& context) override {
        const auto dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({1080*dpi,620*dpi},ImGuiCond_FirstUseEver);
        ui::WindowScope dock("Animator Graph###animator-graph",session_.workspace().open("animator-graph"));
        if (!dock) return;
        auto& doc = session_.documentService<GraphDocument>();
        if (workspace_.document != session_.context().documentId()) {
            workspace_ = {};
            workspace_.document = session_.context().documentId();
        }
        GraphPanel frame{session_,doc,workspace_,context.ui(),doc.data(),doc.revision()};
        if (!workspace_.expanded) { frame.draw(); return; }
        const auto* view = ImGui::GetMainViewport();
        const float top = session_.playing() ? view->WorkSize.y*.54F : 72*dpi;
        ImGui::SetNextWindowPos({view->WorkPos.x+18*dpi,view->WorkPos.y+top});
        ImGui::SetNextWindowSize({view->WorkSize.x-36*dpi,view->WorkSize.y-top-18*dpi});
        ImGui::SetNextWindowBgAlpha(1.F);
        ui::WindowScope desk("Animator Graph###animator-graph-workspace",&workspace_.expanded,
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
        if (desk) {
            // Playback is read-only. Keep the monitoring text legible over the scene.
            const bool monitor = doc.preview() && doc.preview()->live;
            if (monitor) ImGui::PushStyleVar(ImGuiStyleVar_Alpha,1.F);
            frame.draw();
            if (monitor) ImGui::PopStyleVar();
        }
    }
private:
    EditorSession& session_;
    Workspace workspace_;
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session) { return std::make_unique<Panel>(session); }

void Workspace::selectLayer(std::size_t index) {
    layer = index;
    canvas = {};
    maskPath.clear();
    inspector = Inspector::Layer;
    newCondition = 0;
}

bool GraphPanel::button(const char* text, const std::string& key, Style style, bool disabled, bool selected) {
    ImGui::PushID(key.c_str());
    const bool result = ui::button(text,{style,selected,disabled});
    observe(key);
    ImGui::PopID();
    return result;
}

bool GraphPanel::run(const std::string& command, Json args, const std::string& merge) {
    auto result = session.edit(command,std::move(args),merge);
    if (!result) {
        w.error = result.diagnostics.empty() ? "操作失败" : result.diagnostics.front().value("message","操作失败");
        return false;
    }
    w.error.clear();
    if (command == "animator.open") {
        w.file = doc.reference();
        w.selectLayer(0);
        w.source = false;
    }
    return true;
}

bool GraphPanel::change(const std::string& action, Json args, const std::string& merge) {
    args["revision"] = revision;
    args["layer"] = w.layer;
    return run("animator."+action,std::move(args),merge);
}

bool GraphPanel::patch(const std::string& kind, std::size_t index, Json fields, const std::string& merge) {
    Json args{{"fields",std::move(fields)}};
    if (kind != "layer") args["index"] = index;
    return change(kind+".patch",std::move(args),merge.empty() ? "" :
        "animator."+kind+"."+std::to_string(w.layer)+"."+std::to_string(index)+"."+merge);
}

void GraphPanel::toolbar() {
    if (button(w.expanded ? "返回停靠" : "展开图编辑器","expand",Style::Toolbar)) w.expanded = !w.expanded;
    if (ImGui::GetContentRegionAvail().x > 190*ui.dpi) ImGui::SameLine();
    if (button("场景控制器","bound",root ? Style::Default : Style::Primary)) {
        Json args = Json::object();
        const auto* selected = session.context().selectedNode();
        if (selected && session.context().componentData(selected->id,"azure.animator").is_object())
            args["node"] = selected->id;
        run("animator.open",args);
    }
    ImGui::SameLine();
    if (button("选择资产","source",Style::Toolbar,false,w.source)) w.source = !w.source;
    if (!root) return;
    if (ImGui::GetContentRegionAvail().x > 270*ui.dpi) ImGui::SameLine();
    if (button("保存","save",Style::Primary,!doc.dirty())) run("animator.save");
    ImGui::SameLine();
    if (button("重载","reload")) {
        if (doc.dirty()) ImGui::OpenPopup("放弃更改");
        else run("animator.open",{{"asset",doc.reference()},{"node",doc.node()}});
    }
    if (ImGui::BeginPopup("放弃更改")) {
        ImGui::TextUnformatted("放弃未保存的更改并重新读取文件？");
        if (button("放弃并重载","discard",Style::Danger)) {
            run("animator.open",{{"asset",doc.reference()},{"node",doc.node()},{"discard",true}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("取消","keep")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (button("撤销","undo",Style::Default,!session.context().canUndo())) run("history.undo");
    ImGui::SameLine();
    if (button("重做","redo",Style::Default,!session.context().canRedo())) run("history.redo");
    if (ImGui::GetContentRegionAvail().x > 300*ui.dpi) ImGui::SameLine(0,24*ui.dpi);
    const bool playing = doc.preview()->running;
    if (button(playing ? "暂停" : "预览","play",Style::Primary))
        run("animator.preview",{{"action",playing ? "pause" : "play"}});
    ImGui::SameLine();
    if (button("单帧","step")) run("animator.preview",{{"action","step"}});
    ImGui::SameLine();
    if (button("复位","reset")) run("animator.preview",{{"action","reset"}});
    if (ImGui::GetContentRegionAvail().x > 250*ui.dpi) {
        ImGui::SameLine(0,18*ui.dpi);
        ImGui::TextDisabled("%s%s",doc.dirty() ? "*  " : "",doc.reference().c_str());
    }
}

void GraphPanel::source() {
    if (!session.context().isProject()) { ImGui::TextDisabled("请先打开工程"); return; }
    ImGui::SetNextItemWidth(std::max(100*ui.dpi,ImGui::GetContentRegionAvail().x-(root ? 330 : 245)*ui.dpi));
    if (ImGui::BeginCombo("##controller",w.file.empty() ? "选择工程动画图…" : w.file.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            try { w.files=doc.assetChoices(); }
            catch (const std::exception& e) { w.files.clear(); w.error=e.what(); }
        }
        if (w.files.empty()) ImGui::TextDisabled("暂无动画图，可浏览工程目录或新建");
        for (std::size_t i=0; i<w.files.size(); ++i) {
            const auto& file=w.files[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(file.c_str(),file==w.file)) {
                w.file=file;
                w.error.clear();
            }
            if (ImGui::IsItemVisible()) observe("file.option."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observe("file");
    if (ImGui::IsItemHovered() && !w.file.empty()) ImGui::SetTooltip("%s",w.file.c_str());
    try {
        const auto browse=[&](bool folder) {
            PathSelectionRequest request;
            request.title=folder ? "选择新建与导出的工程目录" : "选择工程动画图";
            request.directory=folder;
            request.initialDirectory=w.directory.empty() ? session.context().project().file.parent_path() : w.directory;
            if (!folder) request.extensions={".azureanim",".json"};
            const auto selected=choosePath(request);
            if (selected.cancelled) return;
            if (!selected.diagnostic.empty()) { w.error=selected.diagnostic; return; }
            if (folder) {
                doc.unusedFile(selected.path,false);
                w.directory=selected.path;
            } else w.file=doc.selectedFile(selected.path);
            w.error.clear();
        };
        ui::nextToolbarItem(ui::buttonWidth("选择…"));
        if (button("选择…","browse")) browse(false);
        ui::nextToolbarItem(ui::buttonWidth("打开"));
        if (button("打开","open",Style::Default,w.file.empty() || doc.dirty()))
            run("animator.open",{{"asset",w.file}});
        ui::nextToolbarItem(ui::buttonWidth("目录…"));
        if (button("目录…","folder")) browse(true);
        ui::nextToolbarItem(ui::buttonWidth("新建"));
        if (button("新建","create",Style::Default,doc.dirty()))
            run("animator.open",{{"asset",doc.unusedFile(w.directory,false)},{"create",true}});
        if (root) {
            ui::nextToolbarItem(ui::buttonWidth("导出副本"));
            if (button("导出副本","copy")) {
                const auto copy=doc.unusedFile(w.directory,true);
                if (run("animator.save",{{"copy",copy}})) {
                    w.file=copy;
                    session.log("已导出动画图副本 "+copy);
                }
            }
        }
        ImGui::TextDisabled("新建与导出目录  %s  ·  自动避开已有文件",
                            w.directory.empty() ? "工程资源目录" : w.directory.u8string().c_str());
    } catch (const std::exception& e) { w.error=e.what(); }
}

void GraphPanel::draw() {
    const bool monitor = root && doc.preview()->live;
    if (!monitor) {
        toolbar();
        if (w.source || !root) source();
    }
    if (!w.error.empty() || !doc.error.empty()) ui::resultMessage(w.error.empty() ? doc.error : w.error,true);
    if (!root || revision != doc.revision()) return;
    if (w.layer >= layerCount(*root)) w.selectLayer(0);
    const auto& graph = graphAt(*root,w.layer);
    const auto& clocks = doc.preview()->clocks();
    const auto clock = w.layer < clocks.size() ? clocks.at(w.layer) : LayerClock{};
    const auto* active = clock.state.empty() ? nullptr : &clock;
    const GraphCanvas diagram(graph,active,doc.positions(w.layer));
    auto& state = w.canvas;
    if (state.selectedEdge != ui::noGraphId && state.selectedEdge >= diagram.data.edges.size())
        state.selectedEdge = ui::noGraphId;
    if (state.selectedNode != ui::noGraphId && state.selectedNode >= diagram.data.nodes.size())
        state.selectedNode = ui::noGraphId;
    if (doc.view.value("nodes",std::size_t{}) != diagram.data.nodes.size() ||
        (doc.positions(w.layer).empty() && doc.view.value("edges",std::size_t{}) != diagram.data.edges.size()) ||
        doc.view.value("groups",std::size_t{}) != diagram.data.groups.size() ||
        doc.view.value("expanded",false) != w.expanded || doc.view.value("monitor",false) != monitor)
        state.focus = ui::GraphFocus::FitAll;
    doc.view = {{"monitor",monitor},{"layer",w.layer},{"expanded",w.expanded},{"nodes",diagram.data.nodes.size()},
                {"edges",diagram.data.edges.size()},{"groups",diagram.data.groups.size()},
                {"highlight",diagram.active},{"selectedNode",state.selectedNode},{"selectedEdge",state.selectedEdge}};
    ImGui::Separator();
    const bool compact = ImGui::GetContentRegionAvail().x < 870*ui.dpi || ImGui::GetContentRegionAvail().y < 245*ui.dpi;
    if (compact) { canvas(diagram,active); return; }

    if (monitor) {
        const auto theme = ui::ThemeTokens::dark();
        {
            ui::ChildScope monitorList("##live-clocks",{330*ui.dpi,0},ImGuiChildFlags_Borders);
            if (monitorList) {
                ImGui::TextColored(theme.accent,"场景播放   /   %s",doc.node().c_str());
                ImGui::TextDisabled("%s",doc.reference().c_str());
                ImGui::Separator();
                for (std::size_t i=0; i<std::min(layerCount(*root),clocks.size()); ++i) {
                    const auto& c = clocks[i];
                    ImGui::TextColored(i == w.layer ? theme.warning : theme.text,"%s",layerName(*root,i).c_str());
                    ImGui::SameLine(134*ui.dpi);
                    ImGui::TextUnformatted(c.state.c_str());
                    ImGui::TextDisabled("%.2f s     权重 %.2f     混合 %.1f%%",c.time,c.weight,c.blend*100.);
                    ImGui::Spacing();
                }
            }
        }
        ImGui::SameLine();
        ui::ChildScope center("##live-graph");
        if (center) canvas(diagram,active);
        return;
    }
    const float side = std::clamp(ImGui::GetContentRegionAvail().x*.19F,220*ui.dpi,310*ui.dpi);
    const float inspectorWidth = std::clamp(ImGui::GetContentRegionAvail().x*.25F,300*ui.dpi,420*ui.dpi);
    {
        ui::ChildScope left("##tracks",{side,0},ImGuiChildFlags_Borders);
        if (left) { layers(); parameters(); rigPreview(); }
    }
    if (revision != doc.revision() || w.layer != doc.view.at("layer")) return;
    ImGui::SameLine();
    {
        ui::ChildScope center("##center",{-inspectorWidth-ImGui::GetStyle().ItemSpacing.x,0});
        if (center) canvas(diagram,active);
    }
    if (revision != doc.revision()) return;
    ImGui::SameLine();
    ui::ChildScope right("##details",{0,0},ImGuiChildFlags_Borders);
    if (right) inspector(diagram);
}

void GraphPanel::canvas(const GraphCanvas& diagram, const LayerClock* active) {
    const bool monitor = doc.preview()->live;
    if (!monitor) {
        if (button("适应画布","fit",Style::Toolbar)) w.canvas.focus = ui::GraphFocus::FitAll;
        ImGui::SameLine();
    }
    ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s",layerName(*root,w.layer).c_str());
    if (active) {
        ImGui::SameLine();
        ImGui::TextColored(ui::ThemeTokens::dark().warning,"%s  %s   %.2f s",
            doc.preview()->live ? "Play" : "预览",active->state.c_str(),active->time);
        if (ImGui::GetContentRegionAvail().x > 145*ui.dpi) {
            ImGui::SameLine();
            if (active->blend >= 1) ImGui::TextDisabled("稳定");
            else {
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,ui::ThemeTokens::dark().warning);
                const auto width = std::min(250*ui.dpi,ImGui::GetContentRegionAvail().x);
                ImGui::ProgressBar(active->blend,{width,ImGui::GetTextLineHeight()+4*ui.dpi});
                ImGui::PopStyleColor();
            }
        }
    }
    if (monitor) { diagram.draw(ui,w.canvas,{},active); return; }
    if (w.expanded) ImGui::TextDisabled("拖动输出到输入创建过渡    Alt + 单击断开    滚轮缩放    中键平移");
    ui::NodeGraphEditHooks hooks;
    hooks.revision=revision;
    ui::NodeGraphId sourceNode = ui::noGraphId, targetNode = ui::noGraphId;
    std::vector<ui::NodeGraphId> removed;
    Json points=Json::array();
    hooks.validate=[&](auto from,auto,auto to,auto)->std::string {
        const auto& graph=graphAt(*root,w.layer);
        const auto name=[&](auto id){return graph.at("states").at(id-GraphCanvas::firstState).at("name").template get<std::string>();};
        if (!from) return graph.at("initial")==name(to) ? "此状态已是默认入口。" : "";
        if (root->at("parameters").empty()) return "请先添加过渡参数。";
        return transitionProblem(graph,from==1 ? std::string{} : name(from),name(to),from==1);
    };
    hooks.connect = [&](auto from,auto,auto to,auto) { sourceNode = from; targetNode = to; };
    hooks.disconnectMany = [&](const auto& ids) { removed=ids; };
    hooks.arrange = [&](const ui::NodeGraphPlacements& placed) {
        for (const auto& [id,p]:placed) points.push_back({{"node",id},{"x",p.x},{"y",p.y}});
    };
    diagram.draw(ui,w.canvas,hooks,active);
    if (!points.empty()) { change("arrange",{{"positions",points}}); return; }
    if (targetNode != ui::noGraphId) { connect(sourceNode,targetNode); return; }
    if (!removed.empty()) {
        if (change("disconnect",{{"edges",removed}})) {
            w.canvas.selectedEdge=ui::noGraphId;
            w.inspector=Inspector::Layer;
        }
        return;
    }
    if (ImGui::IsItemClicked()) {
        if (w.canvas.selectedEdge != ui::noGraphId && w.canvas.selectedEdge) w.inspector = Inspector::Transition;
        else w.inspector = w.canvas.selectedNode >= 1 && w.canvas.selectedNode != ui::noGraphId ?
            Inspector::State : Inspector::Layer;
    }
}
}
