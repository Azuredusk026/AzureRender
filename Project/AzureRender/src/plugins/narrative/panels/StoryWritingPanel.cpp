#include "plugins/narrative/panels/NarrativeWorkspace.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/localization/Localization.hpp"
#include "StoryGraphView.hpp"
#include "StoryGraphPane.hpp"
#include "StoryControls.hpp"

#include "ui/Containers.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <string>

namespace azurerender {
void NarrativeWorkspace::drawStoryWritingPanel(const EditorPanelUi& controls) {
    const auto edit=nodeEdit(controls);
    using Json = nlohmann::json;
    using story::label;
    auto& source = narrative::source(*session_);
    try { source.synchronize(); }
    catch (const std::exception& error) { storyError_=error.what(); }
    if (storyLanguage_!=static_cast<int>(ui::language())) {
        storyLanguage_=static_cast<int>(ui::language());
        storyGraph_.reset();
    }
    if (storyDocumentId_ != session_->context().documentId() || storyAsset_ != source.asset()) {
        storyAsset_=source.asset();
        storyDocumentId_ = session_->context().documentId();
        storySnapshot_ = nullptr;
        storyGraphState_ = {};
        storyGraphSearch_.Clear();
        commands_ = {};
        storyChoices_.reset();
        storyVariables_.reset();
        storyCastDraft_.reset();
        inspector_ = {};
        layout_ = {};
        storyTimeline_ = {};
        storyMode_ = StoryMode::Writing;
        hotspots_ = {};
        storyDraftNode_.clear();
        pinnedNode_.clear();
        locateNode_.clear();
        pose_ = {};
    }
    const bool opening = storyDraftNode_.empty() || storyActiveFrame_ + 1 != ImGui::GetFrameCount();
    storyActiveFrame_ = ImGui::GetFrameCount();
    const bool idle = !session_->playing() && !session_->building() && !session_->reimporting() &&
        !session_->context().importing() && !session_->gizmo().active() && !pose_.busy() &&
        !storyTimeline_.busy() && !hotspots_.busy() &&
        !layout_.busy();
    if (idle && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) && source.watching() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput)
        source.poll(std::chrono::steady_clock::now());
    bool refreshed = false;
    const auto refresh = [&] {
        storyGraph_.reset();
        commands_ = {};
        const auto result = session_->edit("story.describe");
        if (!result) {
            // Cache a failed read for this revision. Retry explicitly or on
            // the next project change instead of emitting feedback per frame.
            storySnapshot_ = Json::object();
            storySnapshotRevision_ = source.generation();
            storyError_ = session_->lastError();
            return false;
        }
        storySnapshot_ = result.value;
        storySnapshotRevision_ = source.generation();
        refreshed = true;
        storyError_.clear();
        return true;
    };
    if (storySnapshot_.is_null() || storySnapshotRevision_ != source.generation()) refresh();
    if (!storyGraph_) storyGraph_ = std::make_shared<story::GraphView>(
        storySnapshot_.contains("document") ? storySnapshot_.at("document") : storySnapshot_,
        narrative::sequence(*session_).graph() ? narrative::sequence(*session_).graph()->catalog() : nullptr,
        storySnapshot_.value("positions",Json::object()),!source.asset().empty());
    if (!storySnapshot_.contains("document") || storySnapshot_.at("document").value("storyVersion", 1) != 2) {
        layout_ = {};
        if (storySnapshot_.contains("document"))
            ImGui::TextDisabled("%s",label("Open Workbench to inspect the Story v1 sequence.","請開啟工作台檢視第一版故事序列。"));
        if (!storyError_.empty() || !source.diagnostic().empty()) {
            ui::statusText(storyError_.empty() ? story::message(source.diagnostic()) : story::message(storyError_),ui::StatusKind::Error);
            if (ui::button(label("Refresh","重新整理"),{ui::ButtonVariant::Default,false,!idle,
                            label("Retry loading this story.","重新嘗試載入故事。")})) {
                if (session_->edit("story.source.reload")) storySnapshot_=nullptr;
                else storyError_=session_->lastError();
                return;
            }
            controls.observe("story.source.reload");
            ImGui::SameLine();
            const bool check=ui::button(label("Validate Story","驗證故事"),{ui::ButtonVariant::Default,false,!idle,
                                        label("Inspect the source files for errors.","檢查來源檔案中的錯誤。")});
            controls.observe("story.check");
            story::drawChecks(edit,*storyGraph_,storySnapshot_,idle,check);
        }
        assets_.empty(edit,idle);
        return;
    }
    if (assets_.bound(edit,storySnapshot_,idle)) return;
    if (session_->playing() || session_->building()) {
        ImGui::TextDisabled("%s",label("Return to Edit mode to change the story.","返回編輯模式即可修改故事。"));
        return;
    }
    const auto& document = storySnapshot_.at("document");
    const auto& nodes = document.at("nodes");
    if (nodes.empty()) return;
    const auto seek = [&](const std::string& id, double seconds = 0) {
        const auto& graph=narrative::sequence(*session_).graph();
        if (!graph || !graph->contains(id)) return;
        const auto result = session_->edit("workbench.sequence.seek", {{"node", id}, {"seconds", seconds}});
        if (!result) storyError_ = session_->lastError();
        else { storyError_.clear(); storyDraftNode_ = id; }
    };
    const auto select = [&](const std::string& id, bool jump = true) {
        storyDraftNode_ = id;
        storyChoices_.reset();
        storyGraphState_.selectedNode = storyGraph_->find(id);
        if (opening && storyGraph_->standalone() && nodes.size()>1 && nodes.size()<=story::GraphView::pageSize)
            storyGraphState_.focus=ui::GraphFocus::FitAll;
        else if (opening || nodes.size()>story::GraphView::pageSize)
            storyGraphState_.focus=pinnedNode_.empty() ? ui::GraphFocus::Selected : ui::GraphFocus::FitAll;
        if (jump) seek(id);
    };
    const auto& sequence = narrative::sequence(*session_);
    const auto& cursorNode = sequence.cursor().id;
    const bool editing = !session_->playing() && !session_->building() && sequence.graph();
    const bool layered = sequence.layeredTools();
    if (!layered && (storyMode_ == StoryMode::Explore || storyMode_ == StoryMode::Layout))
        storyMode_ = StoryMode::Writing;
    // A workbench seek already sampled this node. Adopt its selection without
    // jumping to zero, replacing the chosen branch or generating another edit.
    if (editing && !source.pendingRoutes() && !cursorNode.empty() && cursorNode != storyDraftNode_)
        select(cursorNode, false);
    if (editing && !locateNode_.empty()) {
        if (storyGraph_->find(locateNode_)!=ui::noGraphId) {
            select(locateNode_);
            storyGraphState_.selection.clear();
            storyGraphState_.selectedEdge=ui::noGraphId;
            storyGraphState_.focus=ui::GraphFocus::Selected;
        }
        locateNode_.clear();
    }
    auto current = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == storyDraftNode_; });
    if (current == nodes.end()) {
        current = nodes.begin() + (storyGraph_->find(document.at("start"))-1);
        select(current->at("id").get<std::string>(), editing);
    } else if (opening && editing && cursorNode.empty()) {
        seek(storyDraftNode_);
    }
    if (refreshed) {
        storyGraphState_.selectedNode=storyGraph_->find(storyDraftNode_);
        storyGraphState_.selectedEdge=ui::noGraphId;
    }
    using story::Tool;
    const auto area=ImGui::GetContentRegionAvail();
    const bool compact=area.x<820*controls.dpi || area.y<214*controls.dpi;
    const auto action=drawStoryToolbar(edit,*current,idle,layered,compact);
    if (assets_.dialogs(edit,action)) return;
    if (action==Tool::Refresh) {
        if (session_->edit("story.source.reload")) storySnapshot_=nullptr;
        else storyError_=session_->lastError();
        return;
    }
    if (action==Tool::Watch && !session_->edit("story.source.watch",{{"enabled",!source.watching()}}))
        storyError_=session_->lastError();
    if (action==Tool::Discard) {
        edit.apply("story.graph.discard",{{"generation",edit.revision}});
        return;
    }
    if (action==Tool::Play || action==Tool::PlayCurrent) {
        if (action==Tool::PlayCurrent) {
            if (!narrative::playFrom(*session_,storyDraftNode_)) storyError_=session_->lastError();
            else {
                storyError_.clear();
                if (source.asset().empty()) session_->workspace().setVisible("workbench-presets",true);
            }
        } else if (source.asset().empty()) {
            if (!session_->execute(EditorCommand::Play)) storyError_=session_->lastError();
        } else edit.apply("story.preview.play",{{"node",document.at("start")}});
        return;
    }
    if (action==Tool::Expand) expanded_=!expanded_;
    if (storyGraph_->find(pinnedNode_)==ui::noGraphId) pinnedNode_.clear();
    if (action==Tool::Focus || action==Tool::Fit || action==Tool::Pin) {
        setStoryMode(StoryMode::Writing);
        if (action==Tool::Pin) pinnedNode_=pinnedNode_.empty() ? storyDraftNode_ : "";
        storyGraphState_.selectedNode=storyGraph_->find(storyDraftNode_);
        storyGraphState_.focus=action==Tool::Focus ? ui::GraphFocus::Selected : ui::GraphFocus::FitAll;
    }
    if (action==Tool::Search) {
        storyGraphState_.search=storyGraphSearch_.InputBuf;
        const auto& query=storyGraphState_.search;
        const auto found=storyGraph_->matches(document,query);
        if (!found.empty() && !query.empty()) {
            auto id=storyGraph_->find(query);
            if (id==ui::noGraphId) id=found.front();
            if (nodes.at(id-1).at("id")!=edit.id) {
                storyTimeline_.stop();
                hotspots_={};
                select(nodes.at(id-1).at("id"));
            }
            storyGraphState_.selectedNode=id;
            storyGraphState_.focus=pinnedNode_.empty() ? ui::GraphFocus::Selected : ui::GraphFocus::FitAll;
        }
    }
    if (current->at("id")!=storyDraftNode_) return;

    // The owning window draws its popups every frame, independent of whether
    // the menu or the segmented view that launched one is still visible.
    auto target=story::drawChecks(edit,*storyGraph_,storySnapshot_,idle,action==Tool::Validate);
    story::drawChoices(edit,storyChoices_,*storyGraph_,document,*current,idle,action==Tool::Choices);
    const auto reference=story::drawVariables(edit,storyVariables_,*storyGraph_,document,*current,idle,action==Tool::Variables);
    if (!reference.empty()) target=reference;
    if (layered) story::drawCast(edit,storyCastDraft_,inspector_.layers,document,*current,idle,action==Tool::Cast);
    if (source.asset().empty()) story::drawWritingTools(edit,storySnapshot_,action);
    if (!target.empty()) {
        setStoryMode(StoryMode::Writing);
        select(target);
        storyGraphState_.focus=ui::GraphFocus::Selected;
        return;
    }
    if (!edit.revision) return;
    if (!source.diagnostic().empty() && source.diagnostic() != storyError_)
        ui::statusText(story::message(source.diagnostic()), ui::StatusKind::Error);
    if (storyMode_ != StoryMode::Writing) {
        {
            story::PropertyTable node("story.node.select");
            node.row(label("Node","節點"),[&] {
                if (ImGui::BeginCombo("##storyNode", storyDraftNode_.c_str())) {
                    for (const auto& item : nodes) {
                        const auto id = item.at("id").get<std::string>();
                        if (ImGui::Selectable(id.c_str(), id == storyDraftNode_) && id != storyDraftNode_) {
                            storyTimeline_.stop();
                            storyTimeline_ = {};
                            hotspots_ = {};
                            select(id);
                        }
                        controls.observe("story.node." + id);
                    }
                    ImGui::EndCombo();
                }
                controls.observe("story.node");
                story::hint(label("Choose a story node.","選擇故事節點。"));
            });
        }
        if (current->at("id") != storyDraftNode_) return;
        if (session_->playing() || session_->building() || !narrative::sequence(*session_).graph()) {
            layout_ = {};
            ImGui::TextDisabled(label("Return to Edit with a bound story.","請在編輯模式開啟故事。"));
            return;
        }
        if (current->contains("command")) {
            ImGui::TextDisabled(label("Control node. Select a dialogue line to edit timing or layout.","請選取對話來編輯時間或配置。"));
            return;
        }
        if (storyMode_ == StoryMode::Timeline)
            story::drawTimeline(edit,storyTimeline_,storySnapshot_,*current);
        else if (storyMode_ == StoryMode::Explore) hotspots_.draw(edit,document);
        else if (storyMode_ == StoryMode::Layout) layout_.draw(edit,document);
        if (!storyError_.empty()) ui::statusText(story::message(storyError_), ui::StatusKind::Error);
        return;
    }
    if (!storyError_.empty()) ui::statusText(story::message(storyError_), ui::StatusKind::Error);

    // A scale change rebuilds the dock tree. Reframe this graph in its
    // smaller logical area without moving the authored node positions.
    if (graphDpi_!=controls.dpi) {
        if (graphDpi_>0 && storyGraph_->standalone())
            storyGraphState_.focus=nodes.size()<=story::GraphView::pageSize ?
                ui::GraphFocus::FitAll : ui::GraphFocus::Selected;
        graphDpi_=controls.dpi;
    }
    const auto inspectNode=[&] {
        ImGui::SeparatorText(label("Node Inspector","節點屬性"));
        {
            story::PropertyTable summary("story.identity");
            summary.row(label("Section","章節"),[&] {
                ImGui::TextWrapped("%s",storyGraph_->section(storyGraph_->find(storyDraftNode_)).c_str());
            });
            summary.row(label("Node","節點"),[&] { ImGui::TextWrapped("%s",storyDraftNode_.c_str()); });
        }
        if (current->contains("command")) commands_.inspect(edit,*storyGraph_,current->at("command"),nodes);
        else inspector_.draw(edit,document,*current,*storyGraph_,layered);
    };
    if (action==Tool::Inspector) ImGui::OpenPopup("##story-node-inspector");
    const auto available=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(385*controls.dpi,available.x*.94F),
                              std::min(545*controls.dpi,available.y*.83F)},ImGuiCond_Appearing);
    const bool popup=ImGui::BeginPopup("##story-node-inspector");
    if (popup) {
        if (ui::button(label("Close","關閉"),{ui::ButtonVariant::Toolbar,false,false,
                        label("Return to the graph.","返回節點圖。")})) ImGui::CloseCurrentPopup();
        controls.observe("story.node.inspector.close");
        inspectNode();
        ImGui::EndPopup();
    }
    const auto drawGraph=[&] {
        story::drawGraphPane(edit,document,*storyGraph_,storyGraphState_,pinnedNode_,select,
                             storySnapshot_.value("pendingRoutes",false));
    };
    if (compact) {
        // Project-bound stages share a narrow dock with the viewport. Keep
        // direct dialogue editing at the foot of the graph on tall docks.
        const auto space=ImGui::GetContentRegionAvail();
        if (!popup && !current->contains("command") && space.y>360*controls.dpi) {
            if (ImGui::BeginChild("story.canvas",{0,-106*controls.dpi})) drawGraph();
            ImGui::EndChild();
            if (current->at("id")==storyDraftNode_ && edit.revision) {
                ui::ScopedDisabled disabled(!idle,label("Stop previewing to edit dialogue.","停止預覽後即可編輯對話。"));
                inspector_.draw(edit,document,*current,*storyGraph_,layered,true);
            }
        } else drawGraph();
        return;
    }
    if (ImGui::BeginTable("story.writing.columns", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(label("Outline","大綱"), ImGuiTableColumnFlags_WidthFixed, 220 * controls.dpi);
        ImGui::TableSetupColumn(label("Story Graph","故事圖"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(label("Inspector","屬性檢視器"), ImGuiTableColumnFlags_WidthFixed, 310 * controls.dpi);

        ImGui::TableNextColumn();
        ImGui::BeginChild("story.outline");
        if (auto created=commands_.create(edit,*storyGraph_,document); !created.empty()) {
            // The insertion owns the undo record. Selecting its result is part of that edit.
            auto& preview=narrative::sequence(*session_);
            if (!source.pendingRoutes() && preview.graph() && preview.graph()->contains(created))
                preview.seek({created,0});
            storyDraftNode_=std::move(created);
            storyGraphState_.selection.clear();
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndChild();
            ImGui::EndTable();
            return;
        }
        story::drawOutline(edit,document,select);
        ImGui::EndChild();

        ImGui::TableNextColumn();
        drawGraph();
        if (current->at("id") != storyDraftNode_ || edit.revision==0) {
            ImGui::EndTable();
            return;
        }
        ImGui::TableNextColumn();
        ImGui::BeginChild("story.inspector");
        if (!popup) inspectNode();
        ImGui::EndChild();
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
