#include "plugins/narrative/panels/NarrativeWorkspace.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/authoring/StoryLayoutPreview.hpp"
#include "ui/localization/Localization.hpp"
#include "StoryGraphView.hpp"
#include "StoryGraphPane.hpp"

#include "ui/Containers.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <string>

namespace azurerender {
void NarrativeWorkspace::drawStoryWritingPanel() {
    using Json = nlohmann::json;
    if (storyDocumentId_ != session_->context().documentId()) {
        storyDocumentId_ = session_->context().documentId();
        storySnapshot_ = nullptr;
        storyGraphState_ = {};
        storyGraphSearch_.clear();
        commands_.reset();
        storyChoices_.reset();
        storyVariables_.reset();
        storyCastDraft_.reset();
        inspector_ = {};
        storyLayout_.reset();
        storyTimeline_ = {};
        storyMode_ = StoryMode::Writing;
        storyHotspot_ = {};
        storyDraftNode_.clear();
        storyViewportPoseDrag_ = false;
    }
    const bool opening = storyDraftNode_.empty() || storyActiveFrame_ + 1 != ImGui::GetFrameCount();
    storyActiveFrame_ = ImGui::GetFrameCount();
    auto& source = narrative::source(*session_);
    const bool idle = !session_->playing() && !session_->building() && !session_->reimporting() &&
        !session_->context().importing() && !session_->gizmo().active() && !storyViewportPoseDrag_ &&
        !storyTimeline_.drag && !storyTimeline_.resize && !storyTimeline_.running &&
        !storyTimeline_.scrubbing && !storyTimeline_.preview && storyHotspot_.drag < 0 &&
        (!storyLayout_ || !storyLayout_->editing());
    if (idle && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) && source.watching() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput)
        source.poll(std::chrono::steady_clock::now());
    bool refreshed = false;
    const auto refresh = [&] {
        storyGraph_.reset();
        commands_.reset();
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
        narrative::sequence(*session_).graph() ? narrative::sequence(*session_).graph()->catalog() : nullptr);
    const auto reload = [&] {
        ImGui::BeginDisabled(!idle);
        const bool requested = ui::button("Refresh story", {ui::ButtonVariant::Default});
        observeWidget("story.source.reload");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Reload the story, schemas and stage. Replaced files retire their story edits.");
        ImGui::EndDisabled();
        if (requested) {
            if (session_->edit("story.source.reload")) storySnapshot_ = nullptr;
            else storyError_ = session_->lastError();
        }
        return requested;
    };
    if (!storySnapshot_.contains("document") || storySnapshot_.at("document").value("storyVersion", 1) != 2) {
        storyLayout_.reset();
        if (storySnapshot_.contains("document")) ImGui::TextDisabled("Use Workbench to inspect a Story v1 sequence");
        else if (storyError_.empty()) ImGui::TextDisabled("No Story v2 document is bound");
        else ui::statusText(storyError_.c_str(), ui::StatusKind::Error);
        if (!reload()) drawStoryChecks(idle);
        return;
    }
    const auto& document = storySnapshot_.at("document");
    const auto& nodes = document.at("nodes");
    if (nodes.empty()) return;
    const auto seek = [&](const std::string& id, double seconds = 0) {
        if (!narrative::sequence(*session_).graph()) return;
        const auto result = session_->edit("workbench.sequence.seek", {{"node", id}, {"seconds", seconds}});
        if (!result) storyError_ = session_->lastError();
        else { storyError_.clear(); storyDraftNode_ = id; }
    };
    const auto select = [&](const std::string& id, bool jump = true) {
        storyDraftNode_ = id;
        storyChoices_.reset();
        storyGraphState_.selectedNode = storyGraph_->find(id);
        if (opening || nodes.size()>story::GraphView::pageSize) storyGraphState_.focus=ui::GraphFocus::Selected;
        if (jump) seek(id);
    };
    const auto& sequence = narrative::sequence(*session_);
    const auto& cursorNode = sequence.cursor().id;
    const bool editing = !session_->playing() && !session_->building() && sequence.graph();
    const bool layered = sequence.graph() && sequence.graph()->projection().tracks();
    if (!layered && (storyMode_ == StoryMode::Explore || storyMode_ == StoryMode::Layout))
        storyMode_ = StoryMode::Writing;
    // A workbench seek already sampled this node. Adopt its selection without
    // jumping to zero, replacing the chosen branch or generating another edit.
    if (editing && !cursorNode.empty() && cursorNode != storyDraftNode_)
        select(cursorNode, false);
    auto current = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == storyDraftNode_; });
    if (current == nodes.end()) {
        current = nodes.begin();
        select(current->at("id").get<std::string>(), editing);
    } else if (opening && editing && cursorNode.empty()) {
        seek(storyDraftNode_);
    }
    if (refreshed) storyGraphState_.selectedNode=storyGraph_->find(storyDraftNode_);
    const auto mode = [&](StoryMode page, const char* label, const char* id) {
        const auto style = storyMode_ == page ? ui::ButtonVariant::Primary : ui::ButtonVariant::Default;
        if (ui::button(label, {style}) && storyMode_ != page) {
            if (storyTimeline_.preview) narrative::sequence(*session_).reload(document);
            storyTimeline_ = {};
            storyHotspot_ = {};
            storyLayout_.reset();
            storyMode_ = page;
            if (page == StoryMode::Explore || page == StoryMode::Layout) expanded_ = false;
            storyError_.clear();
            storyViewportPoseDrag_ = false;
        }
        observeWidget(id);
    };
    if (storyMode_ == StoryMode::Writing || storyMode_ == StoryMode::Timeline) {
        const bool chineseUi = ui::language() == ui::Language::Chinese;
        if (ui::button(expanded_ ? (chineseUi ? "还原" : "Restore") : (chineseUi ? "展开" : "Expand")))
            expanded_ = !expanded_;
        observeWidget("story.workspace.expand");
        ImGui::SameLine();
    }
    mode(StoryMode::Writing, "Writing", "story.mode.writing");
    ImGui::SameLine();
    mode(StoryMode::Timeline, "Story Timeline", "story.mode.timeline");
    if (layered) {
        ImGui::SameLine();
        mode(StoryMode::Explore, "Explore", "story.mode.explore");
        const auto* layoutLabel=ui::language()==ui::Language::Chinese ? "界面布局" : "UI layout";
        ui::nextToolbarItem(ui::buttonWidth(layoutLabel));
        mode(StoryMode::Layout,layoutLabel,"story.mode.layout");
    }
    ui::nextToolbarItem(ui::buttonWidth("Refresh story"));
    if (reload()) return;
    ui::nextToolbarItem(ImGui::GetFrameHeightWithSpacing() + ImGui::CalcTextSize("Auto reload").x);
    bool watch = source.watching();
    ImGui::BeginDisabled(!idle);
    if (ImGui::Checkbox("Auto reload", &watch) && !session_->edit("story.source.watch", {{"enabled", watch}}))
        storyError_ = session_->lastError();
    observeWidget("story.source.watch");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Watch the manifest, data, chapters and stage. Keep the last good frame on errors.");
    ImGui::EndDisabled();
    if (storyMode_ == StoryMode::Writing) {
        ImGui::BeginDisabled(!idle);
        ui::nextToolbarItem(ui::buttonWidth("Play current node"));
        if (ui::button("Play current node", {ui::ButtonVariant::Primary})) {
            if (!narrative::playFrom(*session_, storyDraftNode_)) storyError_ = session_->lastError();
            else { storyError_.clear(); session_->workspace().setVisible("workbench-presets", true); }
        }
        observeWidget("story.play-current");
        ui::nextToolbarItem(ui::buttonWidth("Play story"));
        if (ui::button("Play story")) static_cast<void>(session_->execute(EditorCommand::Play));
        observeWidget("story.play-story");
        const auto located=drawStoryChecks(idle);
        if (!located.empty()) {
            select(located);
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndDisabled();
            return;
        }
        drawStoryChoices(document,*current,idle);
        const auto reference=drawStoryVariables(document,*current,idle);
        if (!reference.empty()) {
            select(reference);
            storyGraphState_.focus=ui::GraphFocus::Selected;
            ImGui::EndDisabled();
            return;
        }
        if (layered) drawStoryCast(document,*current,idle);
        drawWritingTools(document);
        ImGui::EndDisabled();
    }
    if (!source.diagnostic().empty() && source.diagnostic() != storyError_)
        ui::statusText(source.diagnostic().c_str(), ui::StatusKind::Error);
    if (storyMode_ != StoryMode::Writing) {
        if (ImGui::GetContentRegionAvail().x > 440.F*dpi_) ImGui::SameLine();
        ImGui::SetNextItemWidth(120.F * dpi_);
        if (ImGui::BeginCombo("##storyNode", storyDraftNode_.c_str())) {
            for (const auto& item : nodes) {
                const auto id = item.at("id").get<std::string>();
                if (ImGui::Selectable(id.c_str(), id == storyDraftNode_) && id != storyDraftNode_) {
                    storyTimeline_ = {};
                    storyHotspot_ = {};
                    select(id);
                }
                observeWidget("story.node." + id);
            }
            ImGui::EndCombo();
        }
        observeWidget("story.node");
        if (current->at("id") != storyDraftNode_) return;
        if (session_->playing() || session_->building() || !narrative::sequence(*session_).graph()) {
            storyLayout_.reset();
            ImGui::TextDisabled("Return to Edit with a bound story.");
            return;
        }
        if (current->contains("command")) {
            ImGui::TextDisabled("Control node. Select a dialogue line to edit timing or layout.");
            return;
        }
        if (storyMode_ == StoryMode::Timeline) drawStoryTimeline(document, *current);
        else if (storyMode_ == StoryMode::Explore) drawStoryHotspots(document);
        else if (storyMode_ == StoryMode::Layout) drawStoryLayout(document);
        if (!storyError_.empty()) ui::statusText(storyError_.c_str(), ui::StatusKind::Error);
        return;
    }
    if (!storyError_.empty()) ui::statusText(storyError_.c_str(), ui::StatusKind::Error);

    if (ImGui::BeginTable("story.writing.columns", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Outline", ImGuiTableColumnFlags_WidthFixed, 220 * dpi_);
        ImGui::TableSetupColumn("Story Graph", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 310 * dpi_);

        ImGui::TableNextColumn();
        ImGui::BeginChild("story.outline");
        if (drawCommandCatalog(*current)) {
            ImGui::EndChild();
            ImGui::EndTable();
            return;
        }
        const auto edit=nodeEdit();
        story::drawOutline(edit,document,*current,layered,select);
        ImGui::EndChild();

        ImGui::TableNextColumn();
        story::drawGraphPane(edit,document,*storyGraph_,storyGraphState_,storyGraphSearch_,select);
        if (current->at("id") != storyDraftNode_) {
            ImGui::EndTable();
            return;
        }
        ImGui::TableNextColumn();
        ImGui::BeginChild("story.inspector");
        ImGui::SeparatorText("Node Inspector");
        ImGui::TextDisabled("%s",storyGraph_->section(storyGraph_->find(storyDraftNode_)).c_str());
        ImGui::Text("Node  %s", storyDraftNode_.c_str());
        if (current->contains("command")) drawCommandInspector(*current,nodes);
        else inspector_.draw(edit,document,*current,*storyGraph_,layered);
        ImGui::EndChild();
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
