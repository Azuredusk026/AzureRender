#include "GraphPanel.hpp"
#include "editor/EditorSession.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "platform/PathSelection.hpp"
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

bool GraphPanel::button(const char* text, const std::string& key, Style style, bool disabled, bool selected) {
    ImGui::PushID(key.c_str());
    const bool result = ui::button(ui::tr(text),{style,selected,disabled});
    observe(key);
    ImGui::PopID();
    return result;
}

bool GraphPanel::run(const std::string& command, Json args, const std::string& merge) {
    auto result = session.edit(command,std::move(args),merge);
    if (!result) {
        const std::string fallback=ui::tr("Operation failed.");
        w.error = result.diagnostics.empty() ? fallback : result.diagnostics.front().value("message",fallback);
        return false;
    }
    w.error.clear();
    if (command == "animator.open" || command == "animator.attach") {
        w.file = doc.assetPath();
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
        w.error=ui::tr("Controller created. Select a model with animation clips, then click Attach to Selected.");
}

void GraphPanel::empty() {
    const auto start=ImGui::GetCursorScreenPos(), space=ImGui::GetContentRegionAvail();
    if (ui.observeRect) ui.observeRect("animator.empty",{start.x,start.y,space.x,space.y});
    const bool unavailable=!session.context().isProject();
    const char* reason=unavailable ? ui::tr("Open a project first.") : "";
    const auto action=ui::emptyStateCard({ui::tr("Animator Controller"),
        ui::tr("Create a controller for the selected GameObject, or open one from this project."),
        ui::tr("Create Animator Controller & Attach"),ui::tr("Open Existing…"),unavailable,unavailable,
        reason,reason});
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
        }
        if (ImGui::Selectable(ui::tr("Browse…"))) {
            try { if (browse(false)) run("animator.open",{{"asset",w.file}}); }
            catch (const std::exception& e) { w.error=e.what(); }
        }
        ImGui::EndPopup();
    }
}

void GraphPanel::toolbar() {
    if (button(w.expanded ? "Restore" : "Expand","expand",Style::Toolbar)) {
        w.expanded = !w.expanded;
        if (!root) w.source=w.expanded;
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Scene Controller")));
    if (button("Scene Controller","bound",root ? Style::Default : Style::Primary)) {
        Json args = Json::object();
        const auto* selected = session.context().selectedNode();
        if (selected && session.context().componentData(selected->id,"azure.animator").is_object())
            args["node"] = selected->id;
        run("animator.open",args);
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Select Asset")));
    if (button("Select Asset","source",Style::Toolbar,false,w.source)) w.source = !w.source;
    if (!root || revision!=doc.revision()) return;
    if (const auto* target=session.context().selectedNode(); target && doc.canAttach()) {
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Attach to Selected")));
        if (button("Attach to Selected","attach",Style::Default,doc.dirty())) {
            run("animator.attach",{{"node",target->id},{"revision",revision}});
            return;
        }
        ui::disabledHint(doc.dirty(),ui::tr("Save this controller before attaching it."));
    }
    if (ImGui::GetContentRegionAvail().x > 270*ui.dpi) ImGui::SameLine();
    if (button("Reload","reload")) {
        if (doc.dirty()) ImGui::OpenPopup("##discard-controller");
        else run("animator.open",{{"asset",doc.reference()},{"node",doc.node()}});
    }
    if (ImGui::BeginPopup("##discard-controller")) {
        ImGui::TextUnformatted(ui::tr("Discard unsaved changes and reload this controller?"));
        if (button("Discard and Reload","discard",Style::Danger)) {
            run("animator.open",{{"asset",doc.reference()},{"node",doc.node()},{"discard",true}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (button("Cancel","keep")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (button("Undo","undo",Style::Default,!session.context().canUndo())) run("history.undo");
    ImGui::SameLine();
    if (button("Redo","redo",Style::Default,!session.context().canRedo())) run("history.redo");
    if (ImGui::GetContentRegionAvail().x > 300*ui.dpi) ImGui::SameLine(0,24*ui.dpi);
    const bool playing = doc.preview()->running;
    if (button(playing ? "Pause" : "Preview","play",Style::Primary))
        run("animator.preview",{{"action",playing ? "pause" : "play"}});
    ImGui::SameLine();
    if (button("Step","step")) run("animator.preview",{{"action","step"}});
    ImGui::SameLine();
    if (button("Reset","reset")) run("animator.preview",{{"action","reset"}});
}

bool GraphPanel::browse(bool folder) {
    PathSelectionRequest request;
    request.title=folder ? ui::tr("Choose a folder for new controllers and exports") : ui::tr("Open Animator Controller");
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
    if (!session.context().isProject()) { ImGui::TextDisabled("%s",ui::tr("Open a project first.")); return; }
    ImGui::SetNextItemWidth(std::max(100*ui.dpi,ImGui::GetContentRegionAvail().x-(root ? 330 : 245)*ui.dpi));
    if (ImGui::BeginCombo("##controller",w.file.empty() ? ui::tr("Select Animator Controller…") : w.file.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            try { w.files=doc.assetChoices(); }
            catch (const std::exception& e) { w.files.clear(); w.error=e.what(); }
        }
        if (w.files.empty()) ImGui::TextDisabled("%s",ui::tr("No controllers found. Browse the project or create one."));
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
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Browse…")));
        if (button("Browse…","browse")) browse(false);
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Open")));
        if (button("Open","open",Style::Default,w.file.empty() || doc.dirty()))
            run("animator.open",{{"asset",w.file}});
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Folder…")));
        if (button("Folder…","folder")) browse(true);
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("New")));
        if (button("New","create",Style::Default,doc.dirty())) create(false);
        if (root) {
            ui::nextToolbarItem(ui::buttonWidth(ui::tr("Export Copy")));
            if (button("Export Copy","copy")) {
                const auto copy=doc.unusedFile(w.directory,true);
                if (run("animator.save",{{"copy",copy}})) {
                    w.file=copy;
                    session.log("已导出动画图副本 "+copy);
                }
            }
        }
        ImGui::TextDisabled(ui::tr("Create and export in %s. Existing files are preserved."),
                            w.directory.empty() ? ui::tr("Assets") : w.directory.u8string().c_str());
    } catch (const std::exception& e) { w.error=e.what(); }
}

void GraphPanel::draw() {
    const bool monitor = root && doc.preview()->live;
    if (doc.view.empty() && root) {
        w.file=doc.assetPath();
        w.selectLayer(0);
        w.source=false;
    }
    ImGui::BeginDisabled(session.playing());
    bindingBar();
    ImGui::EndDisabled();
    if (!monitor) {
        toolbar();
        if (w.source) source();
    }
    if (!w.error.empty() || !doc.error.empty()) ui::resultMessage(w.error.empty() ? doc.error : w.error,true);
    if (revision != doc.revision()) return;
    if (!root) { empty(); return; }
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
    if ((doc.positions(w.layer).empty() &&
         (doc.view.value("nodes",std::size_t{}) != diagram.data.nodes.size() ||
          doc.view.value("edges",std::size_t{}) != diagram.data.edges.size())) ||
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
                ImGui::TextColored(theme.accent,ui::tr("Play   /   %s"),doc.node().c_str());
                ImGui::TextDisabled("%s",doc.reference().c_str());
                ImGui::Separator();
                for (std::size_t i=0; i<std::min(layerCount(*root),clocks.size()); ++i) {
                    const auto& c = clocks[i];
                    ImGui::TextColored(i == w.layer ? theme.warning : theme.text,"%s",layerName(*root,i).c_str());
                    ImGui::SameLine(134*ui.dpi);
                    ImGui::TextUnformatted(c.state.c_str());
                    ImGui::TextDisabled(ui::tr("%.2f s     Weight %.2f     Blend %.1f%%"),c.time,c.weight,c.blend*100.);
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
        if (button("Frame All","fit",Style::Toolbar)) w.canvas.focus = ui::GraphFocus::FitAll;
        ImGui::SameLine();
    }
    ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s",layerName(*root,w.layer).c_str());
    if (active) {
        ImGui::SameLine();
        ImGui::TextColored(ui::ThemeTokens::dark().warning,"%s  %s   %.2f s",
            ui::tr(doc.preview()->live ? "Play" : "Preview"),active->state.c_str(),active->time);
        if (ImGui::GetContentRegionAvail().x > 145*ui.dpi) {
            ImGui::SameLine();
            if (active->blend >= 1) ImGui::TextDisabled("%s",ui::tr("Stable"));
            else {
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,ui::ThemeTokens::dark().warning);
                const auto width = std::min(250*ui.dpi,ImGui::GetContentRegionAvail().x);
                ImGui::ProgressBar(active->blend,{width,ImGui::GetTextLineHeight()+4*ui.dpi});
                ImGui::PopStyleColor();
            }
        }
    }
    if (monitor) { diagram.draw(ui,w.canvas,{},active); return; }
    if (w.expanded) ImGui::TextDisabled("%s",ui::tr("Right-click to create a state. Drag between ports to add a transition. Alt-click to disconnect."));
    ui::NodeGraphEditHooks hooks;
    hooks.revision=revision;
    hooks.emptyHint=ui::tr("Right-click to create a state.");
    ui::NodeGraphId sourceNode = ui::noGraphId, targetNode = ui::noGraphId;
    std::vector<ui::NodeGraphId> removed;
    const auto& states=graphAt(*root,w.layer).at("states");
    std::optional<ImVec2> creation;
    std::optional<ui::NodeGraphId> entry;
    std::vector<ui::NodeGraphId> deleted;
    hooks.drawBackgroundContext=[&](ImVec2 position) {
        if (ImGui::BeginMenu(ui::tr("Create State"))) {
            if (ImGui::MenuItem(ui::tr("Empty State"))) creation=position;
            observe("context.empty");
            ImGui::EndMenu();
        }
        observe("context.create");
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
        if (ImGui::MenuItem(ui::tr("Set as Layer Default State"),nullptr,initial,!initial)) entry=index;
        observe("context.default");
        if (ImGui::MenuItem(ui::tr("Delete State"),"Del",false,states.size()>1)) hooks.removeNodes({id});
        observe("context.delete");
        ui::disabledHint(states.size()==1,ui::tr("A layer requires at least one state."));
    };
    Json points=Json::array();
    hooks.validate=[&](auto from,auto,auto to,auto)->std::string {
        const auto& graph=graphAt(*root,w.layer);
        const auto name=[&](auto id){return graph.at("states").at(id-GraphCanvas::firstState).at("name").template get<std::string>();};
        if (!from) return graph.at("initial")==name(to) ? ui::tr("This is already the default state.") : "";
        if (root->at("parameters").empty()) return ui::tr("Add a parameter first.");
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
