#include "plugins/narrative/panels/NarrativeWorkspace.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/localization/Localization.hpp"
#include "StoryGraphView.hpp"
#include "StoryGraphPane.hpp"
#include "StoryLabels.hpp"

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
        storyGraphSearch_.clear();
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
    const auto reload = [&] {
        ImGui::BeginDisabled(!idle);
        const bool requested = ui::button(label("Refresh","重新載入故事"), {ui::ButtonVariant::Default});
        controls.observe("story.source.reload");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(label("Reload the story, schemas and stage. Replaced files retire their story edits.","重新載入故事、結構與舞台。替換檔案後會清除其編輯歷程。"));
        ImGui::EndDisabled();
        if (requested) {
            if (session_->edit("story.source.reload")) storySnapshot_ = nullptr;
            else storyError_ = session_->lastError();
        }
        return requested;
    };
    if (!storySnapshot_.contains("document") || storySnapshot_.at("document").value("storyVersion", 1) != 2) {
        layout_ = {};
        if (storySnapshot_.contains("document"))
            ImGui::TextDisabled("%s",label("Open Workbench to inspect the Story v1 sequence.","請開啟工作台檢視第一版故事序列。"));
        if (!storyError_.empty() || !source.diagnostic().empty()) {
            ui::statusText(storyError_.empty() ? story::message(source.diagnostic()) : story::message(storyError_),ui::StatusKind::Error);
            if (reload()) return;
            story::drawChecks(edit,*storyGraph_,storySnapshot_,idle);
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
    const auto mode = [&](StoryMode page, const char* label, const char* id) {
        const auto style = storyMode_ == page ? ui::ButtonVariant::Primary : ui::ButtonVariant::Default;
        if (ui::button(label, {style}) && storyMode_ != page) {
            storyTimeline_.stop();
            storyTimeline_ = {};
            hotspots_ = {};
            layout_ = {};
            storyMode_ = page;
            if (page == StoryMode::Explore || page == StoryMode::Layout) expanded_ = false;
            storyError_.clear();
            pose_={};
        }
        controls.observe(id);
    };
    if (storyMode_ == StoryMode::Writing || storyMode_ == StoryMode::Timeline) {
        const auto* expand=expanded_ ? label("Restore","還原") : label("Expand","展開");
        ui::nextToolbarItem(ui::buttonWidth(expand));
        if (ui::button(expand))
            expanded_ = !expanded_;
        controls.observe("story.workspace.expand");
        ImGui::SameLine();
    }
    mode(StoryMode::Writing, label("Graph","節點圖"), "story.mode.writing");
    if (source.asset().empty()) {
        ui::nextToolbarItem(ui::buttonWidth(label("Story Timeline","故事時間軸")));
        mode(StoryMode::Timeline, label("Story Timeline","故事時間軸"), "story.mode.timeline");
    }
    if (layered) {
        ImGui::SameLine();
        mode(StoryMode::Explore, label("Explore","探索"), "story.mode.explore");
        const auto* layoutLabel=label("UI Layout","介面配置");
        ui::nextToolbarItem(ui::buttonWidth(layoutLabel));
        mode(StoryMode::Layout,layoutLabel,"story.mode.layout");
    }
    ui::nextToolbarItem(ui::buttonWidth(label("Refresh","重新載入故事")));
    if (reload()) return;
    ui::nextToolbarItem(ImGui::GetFrameHeightWithSpacing() + ImGui::CalcTextSize(label("Auto Reload","自動載入")).x);
    bool watch = source.watching();
    ImGui::BeginDisabled(!idle);
    if (ImGui::Checkbox(label("Auto Reload","自動載入"), &watch) && !session_->edit("story.source.watch", {{"enabled", watch}}))
        storyError_ = session_->lastError();
    controls.observe("story.source.watch");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(label("Watch the manifest, data, chapters and stage. Keep the last good frame on errors.","監看來源檔案。發生錯誤時保留上一次有效的預覽。"));
    ImGui::EndDisabled();
    if (storyMode_ == StoryMode::Writing) {
        ImGui::BeginDisabled(!idle);
        ui::nextToolbarItem(ui::buttonWidth(label("Play From Here","從這裡播放")));
        if (ui::button(label("Play From Here","從這裡播放"), {ui::ButtonVariant::Primary})) {
            if (!narrative::playFrom(*session_, storyDraftNode_)) storyError_ = session_->lastError();
            else { storyError_.clear(); if (source.asset().empty()) session_->workspace().setVisible("workbench-presets", true); }
        }
        controls.observe("story.play-current");
        ui::nextToolbarItem(ui::buttonWidth(label("Play Story","播放故事")));
        if (ui::button(label("Play Story","播放故事"))) {
            if (source.asset().empty()) static_cast<void>(session_->execute(EditorCommand::Play));
            else edit.apply("story.preview.play",{{"node",document.at("start")}});
        }
        controls.observe("story.play-story");
        const auto located=story::drawChecks(edit,*storyGraph_,storySnapshot_,idle);
        if (!located.empty()) {
            select(located);
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndDisabled();
            return;
        }
        story::drawChoices(edit,storyChoices_,*storyGraph_,document,*current,idle);
        const auto reference=story::drawVariables(edit,storyVariables_,*storyGraph_,document,*current,idle);
        if (!reference.empty()) {
            select(reference);
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndDisabled();
            return;
        }
        if (layered) story::drawCast(edit,storyCastDraft_,inspector_.layers,document,*current,idle);
        if (source.asset().empty()) story::drawWritingTools(edit,storySnapshot_);
        ImGui::EndDisabled();
    }
    if (storySnapshot_.value("pendingRoutes",false)) {
        ImGui::TextColored(ui::ThemeTokens::dark().warning,"%s",
            label("Connect the remaining outputs to finish this draft.","請連接剩餘的輸出以完成草稿。"));
        controls.observe("story.graph.pending");
        ui::nextToolbarItem(ui::buttonWidth(label("Discard Draft","放棄草稿")));
        if (ui::button(label("Discard Draft","放棄草稿"),{ui::ButtonVariant::Default,false,!idle}))
            edit.apply("story.graph.discard",{{"generation",edit.revision}});
        controls.observe("story.graph.discard");
    }
    if (!source.diagnostic().empty() && source.diagnostic() != storyError_)
        ui::statusText(story::message(source.diagnostic()), ui::StatusKind::Error);
    if (storyMode_ != StoryMode::Writing) {
        ui::nextToolbarItem(120.F * controls.dpi);
        ImGui::SetNextItemWidth(120.F * controls.dpi);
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
        ImGui::TextDisabled("%s",storyGraph_->section(storyGraph_->find(storyDraftNode_)).c_str());
        ImGui::Text(label("Node  %s","節點  %s"), storyDraftNode_.c_str());
        if (current->contains("command")) commands_.inspect(edit,*storyGraph_,current->at("command"),nodes);
        else inspector_.draw(edit,document,*current,*storyGraph_,layered);
    };
    const auto space=ImGui::GetContentRegionAvail();
    if (space.x<820*controls.dpi || space.y<180*controls.dpi) {
        // Small windows can be narrower than both sidebars even in Expand.
        const auto* inspector=label("Node Inspector…","節點屬性…");
        ui::nextToolbarItem(ui::buttonWidth(inspector));
        if (ui::button(inspector,{ui::ButtonVariant::Default,false,!idle}))
            ImGui::OpenPopup("##story-node-inspector");
        controls.observe("story.node.inspector");
        const auto available=ImGui::GetMainViewport()->WorkSize;
        ImGui::SetNextWindowSize({std::min(385*controls.dpi,available.x*.94F),
                                  std::min(495*controls.dpi,available.y*.83F)},ImGuiCond_Appearing);
        if (ImGui::BeginPopup("##story-node-inspector")) {
            if (ui::button(label("Close","關閉"))) ImGui::CloseCurrentPopup();
            controls.observe("story.node.inspector.close");
            inspectNode();
            ImGui::EndPopup();
        } else if (!current->contains("command") && space.y>360*controls.dpi) {
            // Keep direct line editing beside the stage in tall, narrow docks.
            ImGui::BeginDisabled(!idle);
            inspector_.draw(edit,document,*current,*storyGraph_,layered,true);
            ImGui::EndDisabled();
        }
        story::drawGraphPane(edit,document,*storyGraph_,storyGraphState_,storyGraphSearch_,pinnedNode_,select);
        return;
    }
    if (ImGui::BeginTable("story.writing.columns", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(label("Outline","大綱"), ImGuiTableColumnFlags_WidthFixed, 220 * controls.dpi);
        ImGui::TableSetupColumn(label("Story Graph","故事圖"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(label("Inspector","屬性檢視器"), ImGuiTableColumnFlags_WidthFixed, 310 * controls.dpi);

        ImGui::TableNextColumn();
        ImGui::BeginChild("story.outline");
        if (auto created=commands_.create(edit,*storyGraph_); !created.empty()) {
            narrative::sequence(*session_).seek({created,0});
            storyDraftNode_=std::move(created);
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndChild();
            ImGui::EndTable();
            return;
        }
        story::drawOutline(edit,document,*current,layered,select);
        ImGui::EndChild();

        ImGui::TableNextColumn();
        story::drawGraphPane(edit,document,*storyGraph_,storyGraphState_,storyGraphSearch_,pinnedNode_,select);
        if (current->at("id") != storyDraftNode_ || edit.revision==0) {
            ImGui::EndTable();
            return;
        }
        ImGui::TableNextColumn();
        ImGui::BeginChild("story.inspector");
        inspectNode();
        ImGui::EndChild();
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
