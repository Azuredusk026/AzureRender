#include "GraphPanel.hpp"
#include "editor/EditorSession.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "ui/Containers.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>
#include <set>

namespace azurerender::animator_graph {
using Style = ui::ButtonVariant;
namespace {
class Panel final : public IEditorPanel {
public:
    explicit Panel(EditorSession& session) : session_(session) {}
    std::string_view id() const noexcept override { return "animator-graph"; }
    std::string_view title() const noexcept override { return "Animator"; }

    void draw(PanelContext& context) override {
        const auto dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({1080*dpi,620*dpi},ImGuiCond_FirstUseEver);
        ui::WindowScope dock(ui::tr("Animator###animator-graph"),session_.workspace().open("animator-graph"));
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
        ui::WindowScope desk(ui::tr("Animator###animator-graph-workspace"),&workspace_.expanded,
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

bool GraphPanel::button(const char* text, const std::string& key, const char* tooltip, Style style, bool disabled) {
    ImGui::PushID(key.c_str());
    const bool result = ui::button(text,{style,false,disabled,tooltip});
    observe(key);
    ImGui::PopID();
    return result;
}

bool GraphPanel::run(const std::string& command, Json args, const std::string& merge) {
    auto result = session.edit(command,std::move(args),merge);
    if (!result) {
        const std::string fallback=caption("Operation failed.","操作失敗。");
        w.error = result.diagnostics.empty() ? fallback : result.diagnostics.front().value("message",fallback);
        return false;
    }
    w.error.clear();
    if (command == "animator.open" || command == "animator.attach") {
        w.file = doc.assetPath();
        w.selectLayer(0);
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

void GraphPanel::bindingBar() {
    const auto node=doc.node();
    std::string label;
    if (!node.empty())
        for (const auto& item:session.context().scene().nodes)
            if (item.id==node) { label=item.name.empty() ? item.id : item.name; break; }
    const auto asset=doc.assetPath();
    ImGui::BeginGroup();
    const auto action=ui::assetBindingBar({asset,label,doc.dirty()});
    observe("save");
    ImGui::EndGroup();
    observe("binding");
    if (action==ui::AssetBindingAction::SelectObject) run("node.select",{{"id",node}});
    if (action==ui::AssetBindingAction::Ping && run("reference.reveal",{{"kind","asset"},{"id",asset}})) {
        try { asset_editor::focus(session,"assets"); w.expanded=false; }
        catch (const std::exception& e) { w.error=e.what(); }
    }
    if (action==ui::AssetBindingAction::Save) run("animator.save");
}

void GraphPanel::create(bool attach) {
    const auto destination=doc.unusedFile(w.directory,false);
    Json args{{"destination",destination}};
    const auto* selected=session.context().selectedNode();
    const bool requested=attach && selected;
    if (requested) args["node"]=selected->id;
    if (!run("animator.create",std::move(args))) return;
    if (run("animator.open",{{"asset",destination}}) && requested && doc.node().empty())
        w.error=caption("Controller created. Select an animated model, then choose Attach to Selected from the menu.","已建立控制器。請選擇含動畫片段的模型，再從選單選擇「掛載至所選物件」。");
}

void GraphPanel::empty() {
    const auto start=ImGui::GetCursorScreenPos(), space=ImGui::GetContentRegionAvail();
    if (ui.observeRect) ui.observeRect("animator.empty",{start.x,start.y,space.x,space.y});
    const bool unavailable=!session.context().isProject();
    const char* reason=unavailable ? ui::tr("Open a project first.") : "";
    const auto action=ui::emptyStateCard({caption("Animator Controller","動畫控制器"),
        caption("Create a controller for the selected GameObject, or open one from this project.","為所選遊戲物件建立動畫控制器，或開啟專案中已有的控制器。"),
        caption("Create Animator Controller & Attach","建立並掛載動畫控制器"),caption("Open Existing…","開啟現有控制器…"),unavailable,unavailable,
        unavailable ? reason : caption("Create a controller and attach it if a compatible model is selected.","建立控制器，若已選取相容模型則一併掛載。"),
        unavailable ? reason : caption("Browse controllers in this project.","瀏覽專案中的控制器。")});
    try {
        if (action==ui::EmptyStateAction::Primary) create(true);
        if (action==ui::EmptyStateAction::Secondary) {
            w.files=doc.assetChoices();
            ImGui::OpenPopup("##open-controller");
        }
    } catch (const std::exception& e) { w.error=e.what(); }
    if (ImGui::BeginPopup("##open-controller")) {
        for (std::size_t i=0;i<w.files.size();++i) {
            if (ImGui::Selectable(w.files[i].c_str())) run("animator.open",{{"asset",w.files[i]}});
            observe("existing."+std::to_string(i));
            hint(w.files[i].c_str());
        }
        if (ImGui::Selectable(caption("Browse…","瀏覽…"))) {
            try { if (browse(false)) run("animator.open",{{"asset",w.file}}); }
            catch (const std::exception& e) { w.error=e.what(); }
        }
        hint(caption("Browse controller files in this project.","瀏覽專案中的控制器檔案。"));
        ImGui::EndPopup();
    }
}

void GraphPanel::draw() {
    const bool monitor = root && doc.preview()->live;
    const bool expanded = w.expanded;
    if (doc.view.empty() && root) {
        w.file=doc.assetPath();
        w.selectLayer(0);
    }
    if (root && w.layer >= layerCount(*root)) w.selectLayer(0);
    ImGui::BeginDisabled(session.playing());
    bindingBar();
    ImGui::EndDisabled();
    toolbar();
    if (!w.error.empty() || !doc.error.empty()) ui::resultMessage(w.error.empty() ? doc.error : w.error,true);
    if (revision != doc.revision()) return;
    if (!root) { empty(); return; }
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
    if ((doc.positions(w.layer).empty() &&
         (doc.view.value("nodes",std::size_t{}) != diagram.data.nodes.size() ||
          doc.view.value("edges",std::size_t{}) != diagram.data.edges.size())) ||
        doc.view.value("groups",std::size_t{}) != diagram.data.groups.size() ||
        doc.view.value("expanded",false) != expanded || doc.view.value("monitor",false) != monitor)
        state.focus = ui::GraphFocus::FitAll;
    doc.view = {{"monitor",monitor},{"layer",w.layer},{"expanded",expanded},{"nodes",diagram.data.nodes.size()},
                {"edges",diagram.data.edges.size()},{"groups",diagram.data.groups.size()},
                {"highlight",diagram.active},{"selectedNode",state.selectedNode},{"selectedEdge",state.selectedEdge}};
    const bool compact = ImGui::GetContentRegionAvail().x < 870*ui.dpi;
    if (ImGui::GetContentRegionAvail().x < 600*ui.dpi || ImGui::GetContentRegionAvail().y < 165*ui.dpi) {
        canvas(diagram,active);
        return;
    }

    if (monitor) {
        const auto theme = ui::ThemeTokens::dark();
        {
            ui::ChildScope monitorList("##live-clocks",{330*ui.dpi,0},ImGuiChildFlags_Borders);
            if (monitorList) {
                ImGui::TextColored(theme.accent,caption("Play   /   %s","播放   /   %s"),doc.node().c_str());
                ImGui::TextDisabled("%s",doc.reference().c_str());
                ImGui::Separator();
                for (std::size_t i=0; i<std::min(layerCount(*root),clocks.size()); ++i) {
                    const auto& c = clocks[i];
                    ImGui::TextColored(i == w.layer ? theme.warning : theme.text,"%s",layerName(*root,i).c_str());
                    ImGui::SameLine(134*ui.dpi);
                    ImGui::TextUnformatted(c.state.c_str());
                    ImGui::TextDisabled(caption("%.2f s     Weight %.2f     Blend %.1f%%","%.2f 秒     權重 %.2f     混合 %.1f%%"),c.time,c.weight,c.blend*100.);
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
    if (!compact) {
        ui::ChildScope left("##tracks",{side,0},ImGuiChildFlags_Borders);
        if (left) { layers(); parameters(); rigPreview(); }
    }
    if (revision != doc.revision() || w.layer != doc.view.at("layer")) return;
    if (!compact) ImGui::SameLine();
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
    if (monitor) { diagram.draw(ui,w.canvas,{},active); return; }
    ui::NodeGraphEditHooks hooks;
    hooks.revision=revision;
    hooks.emptyHint=caption("Right-click to create a state.","按右鍵建立狀態。");
    ui::NodeGraphId sourceNode = ui::noGraphId, targetNode = ui::noGraphId;
    std::vector<ui::NodeGraphId> removed;
    const auto& states=graphAt(*root,w.layer).at("states");
    std::optional<ImVec2> creation;
    std::optional<ui::NodeGraphId> entry;
    std::vector<ui::NodeGraphId> deleted;
    hooks.drawBackgroundContext=[&](ImVec2 position) {
        if (ImGui::BeginMenu(caption("Create State","建立狀態"))) {
            if (ImGui::MenuItem(caption("Empty State","空白狀態"))) creation=position;
            observe("context.empty");
            hint(caption("Add a state at this point.","在此處新增狀態。"));
            ImGui::EndMenu();
        }
        observe("context.create");
        hint(caption("Choose the state to add here.","選擇要在此處新增的狀態。"));
        // The shared canvas appends Frame All and handles the F shortcut.
    };
    hooks.removeNodes=[&](const auto& ids) {
        for (const auto id:ids)
            if (id>=GraphCanvas::firstState && id<diagram.data.nodes.size())
                deleted.push_back(id-GraphCanvas::firstState);
    };
    hooks.drawNodeContext=[&](ui::NodeGraphId id) {
        if (id<GraphCanvas::firstState) { ImGui::CloseCurrentPopup(); return; }
        const auto index=id-GraphCanvas::firstState;
        const bool initial=graphAt(*root,w.layer).at("initial")==states.at(index).at("name");
        if (ImGui::MenuItem(caption("Set as Layer Default State","設為圖層預設狀態"),nullptr,initial,!initial)) entry=index;
        observe("context.default");
        hint(initial ? caption("This is already the default state.","這已是預設狀態。") : caption("Start this layer in the selected state.","將所選狀態設為此圖層的起始狀態。"));
        if (ImGui::MenuItem(caption("Delete State","刪除狀態"),"Del",false,states.size()>1)) hooks.removeNodes({id});
        observe("context.delete");
        hint(states.size()==1 ? caption("A layer requires at least one state.","每個圖層至少需要一個狀態。") :
             caption("Remove this state and its transitions.","刪除此狀態及相關轉場。"));
    };
    Json points=Json::array();
    hooks.validate=[&](auto from,auto,auto to,auto)->std::string {
        const auto& graph=graphAt(*root,w.layer);
        const auto name=[&](auto id){return graph.at("states").at(id-GraphCanvas::firstState).at("name").template get<std::string>();};
        if (!from) return graph.at("initial")==name(to) ? caption("This is already the default state.","這已是預設狀態。") : "";
        if (root->at("parameters").empty()) return caption("Add a parameter first.","請先新增參數。");
        return transitionProblem(graph,from==1 ? std::string{} : name(from),name(to),from==1);
    };
    hooks.connect = [&](auto from,auto,auto to,auto) { sourceNode = from; targetNode = to; };
    hooks.disconnectMany = [&](const auto& ids) { removed=ids; };
    hooks.arrange = [&](const ui::NodeGraphPlacements& placed) {
        for (const auto& [id,p]:placed) points.push_back({{"node",id},{"x",p.x},{"y",p.y}});
    };
    diagram.draw(ui,w.canvas,hooks,active);
    if (creation) {
        std::set<std::string> names;
        for (const auto& state:states) names.insert(state.at("name").get<std::string>());
        std::string name="New State";
        for (unsigned i=1;names.count(name);++i) name="New State "+std::to_string(i);
        if (change("state.add",{{"fields",{{"name",name}}},{"position",{creation->x,creation->y}}})) {
            w.canvas.selection.clear();
            w.canvas.selectedNode=static_cast<ui::NodeGraphId>(states.size())+GraphCanvas::firstState;
            w.canvas.selectedEdge=w.canvas.selectedResource=ui::noGraphId;
            w.inspector=Inspector::State;
        }
        return;
    }
    if (entry) {
        if (change("state.entry",{{"index",*entry}})) w.inspector=Inspector::State;
        return;
    }
    if (!deleted.empty()) {
        if (change("state.remove-many",{{"indices",deleted}})) {
            w.canvas.selection.clear();
            w.canvas.selectedNode=w.canvas.selectedEdge=w.canvas.selectedResource=ui::noGraphId;
            w.inspector=Inspector::Layer;
        }
        return;
    }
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
