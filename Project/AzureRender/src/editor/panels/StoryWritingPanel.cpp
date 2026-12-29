#include "editor/ImGuiEditorLayer.hpp"
#include "editor/story/StorySourceSession.hpp"
#include "editor/story/StoryLayoutPreview.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/panels/StoryGraphView.hpp"

#include "ui/Containers.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace azurerender {
namespace {
using Json = nlohmann::json;

std::string compactJson(const Json& value) {
    return value.is_object() && value.empty() ? "" : value.dump();
}

} // namespace

void ImGuiEditorLayer::drawStoryWritingPanel() {
    using Json = nlohmann::json;
    if (storyDocumentId_ != session_->context().documentId()) {
        storyDocumentId_ = session_->context().documentId();
        storySnapshot_ = nullptr;
        storyGraphState_ = {};
        storyGraphSearch_.clear();
        storyLayout_.reset();
        storyTimeline_ = {};
        storyMode_ = StoryMode::Writing;
        storyHotspot_ = {};
        storyDraftNode_.clear();
        storyDraftSpeaker_.clear();
        storyDraftText_.clear();
        storyViewportPoseDrag_ = false;
    }
    const bool opening = storyDraftNode_.empty() || storyActiveFrame_ + 1 != ImGui::GetFrameCount();
    storyActiveFrame_ = ImGui::GetFrameCount();
    auto& source = session_->storySource();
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
        storySnapshot_.contains("document") ? storySnapshot_.at("document") : storySnapshot_);
    const auto reload = [&] {
        ImGui::BeginDisabled(!idle);
        const bool requested = ui::button("Refresh story", {ui::ButtonVariant::Default});
        observeWidget("story.source.reload");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Reload the story and 2D parameters. Replaced files retire their story edits.");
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
        if (!session_->workbenchPresets().sequence().scene()) return;
        const auto result = session_->edit("workbench.sequence.seek", {{"node", id}, {"seconds", seconds}});
        if (!result) storyError_ = session_->lastError();
        else { storyError_.clear(); storyDraftNode_ = id; }
    };
    const auto patch = [&](const std::string& field, const Json& value, const std::string& merge = std::string{}) {
        const auto result = session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", field}, {"value", value}}, merge);
        if (!result) storyError_ = session_->lastError();
        else { storyError_.clear(); storySnapshotRevision_ = 0; }
    };
    const auto mutate = [&](const std::string& operation, Json request) {
        request["operation"] = operation;
        const auto result = session_->edit(operation == "insert" ? "story.node.insert" :
            operation == "delete" ? "story.node.delete" : operation == "reorder" ? "story.node.reorder" : "story.node.bind-draft", request);
        if (!result) storyError_ = session_->lastError();
        else { storyError_.clear(); storySnapshotRevision_ = 0; }
    };
    const auto select = [&](const std::string& id, bool jump = true) {
        storyDraftNode_ = id;
        storyDraftSpeaker_.clear(); storyDraftText_.clear(); storyDraftExpression_.clear();
        storyDraftPreset_.clear(); storyDraftTheme_.clear(); storyDraftTransition_ = 0;
        storyDraftPoseActor_.clear(); storyDraftPoseX_ = storyDraftPoseY_ = 0; storyDraftPoseScale_ = 1;
        storyDraftAudioEntity_.clear(); storyDraftAudioVolume_ = 1; storyDraftAudioFade_ = 0;
        storyChoiceDrafts_.clear(); storyChoiceTargets_.clear(); storyChoiceWhenDrafts_.clear(); storyChoiceSetDrafts_.clear();
        storyGraphState_.selectedNode = storyGraph_->find(id);
        if (opening || nodes.size()>story::GraphView::pageSize) storyGraphState_.focus=ui::GraphFocus::Selected;
        if (jump) seek(id);
    };
    const auto& sequence = session_->workbenchPresets().sequence();
    const auto& cursorNode = sequence.cursor().id;
    const bool editing = !session_->playing() && !session_->building() && sequence.scene();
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
    const auto loadPose = [&](const Json& actor) {
        storyDraftPoseActor_ = actor.value("actor", std::string{});
        storyDraftExpression_ = actor.value("expression", std::string{});
        const auto offset = actor.value("offset", Json::array({0, 0}));
        storyDraftPoseX_ = storyDraftPoseY_ = 0;
        if (offset.is_array() && offset.size() == 2) {
            storyDraftPoseX_ = offset[0];
            storyDraftPoseY_ = offset[1];
        }
        storyDraftPoseScale_ = actor.value("scale", 1.0F);
    };
    // History restores the asset and its preview cursor together. A non-empty
    // inspector still has to adopt the restored revision, including cleared fields.
    if (refreshed || (storyDraftSpeaker_.empty() && storyDraftText_.empty())) {
        storyDraftSpeaker_ = story::graphSpeaker(document, *current);
        storyDraftText_ = current->value("text", std::string{});
        storyDraftPreset_ = current->value("preset", std::string{});
        storyDraftTheme_ = current->value("theme", document.at("skin").value("theme", std::string{}));
        storyDraftTransition_ = static_cast<float>(current->value("transition", 0.0));
        if (current->contains("actors") && !current->at("actors").empty()) {
            const auto& actors = current->at("actors");
            const auto found = std::find_if(actors.begin(), actors.end(), [&](const auto& row) {
                return row.value("actor", "") == storyDraftPoseActor_;
            });
            loadPose(found == actors.end() ? actors.front() : *found);
        } else loadPose(Json::object());
        storyChoiceDrafts_.clear(); storyChoiceTargets_.clear(); storyChoiceWhenDrafts_.clear(); storyChoiceSetDrafts_.clear();
        for (const auto& choice : current->value("choices", Json::array())) {
            storyChoiceDrafts_.push_back(choice.value("text", std::string{}));
            storyChoiceTargets_.push_back(choice.value("next", choice.value("link", std::string{})));
            storyChoiceWhenDrafts_.push_back(compactJson(choice.value("when", Json::object())));
            storyChoiceSetDrafts_.push_back(compactJson(choice.value("set", Json::object())));
        }
        storyDraftAudioEntity_.clear();
        storyDraftAudioVolume_ = 1;
        storyDraftAudioFade_ = 0;
        if (current->contains("audio") && !current->at("audio").empty()) {
            const auto& cue = current->at("audio").front();
            storyDraftAudioEntity_ = cue.value("entity", std::string{});
            storyDraftAudioVolume_ = cue.value("volume", 1.F);
            storyDraftAudioFade_ = cue.value("fadeSeconds", 0.F);
        }
    }
    const auto mode = [&](StoryMode page, const char* label, const char* id) {
        const auto style = storyMode_ == page ? ui::ButtonVariant::Primary : ui::ButtonVariant::Default;
        if (ui::button(label, {style}) && storyMode_ != page) {
            if (storyTimeline_.preview) session_->workbenchPresets().sequence().reload(document);
            storyTimeline_ = {};
            storyHotspot_ = {};
            storyLayout_.reset();
            storyMode_ = page;
            storyError_.clear();
            storyViewportPoseDrag_ = false;
            storyDraftSpeaker_.clear();
            storyDraftText_.clear();
        }
        observeWidget(id);
    };
    mode(StoryMode::Writing, "Writing", "story.mode.writing");
    ImGui::SameLine();
    mode(StoryMode::Timeline, "Story Timeline", "story.mode.timeline");
    ImGui::SameLine();
    mode(StoryMode::Explore, "Explore", "story.mode.explore");
    const auto* layoutLabel=ui::language()==ui::Language::Chinese ? "界面布局" : "UI layout";
    ui::nextToolbarItem(ui::buttonWidth(layoutLabel));
    mode(StoryMode::Layout,layoutLabel,"story.mode.layout");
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
            if (!session_->playStoryPreview(storyDraftNode_)) storyError_ = session_->lastError();
            else { storyError_.clear(); workspace_.setVisible("workbench-presets", true); }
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
        const bool chinese = ui::language()==ui::Language::Chinese;
        const auto exportText = [&](bool chapters, const std::string& target) {
            const auto result = session_->edit("story.locale.export", {{"byChapter",chapters},{"locale",target}});
            if (!result) { storyError_ = session_->lastError(); return; }
            storyError_.clear();
            const auto& info = result.value;
            auto report = info.at("count").dump() + (chinese ? " 条文案，" : " strings, ") +
                          info.at("modules").dump() + (chinese ? " 个模块" : " modules");
            if (info.contains("missing"))
                report += (chinese ? "，待译 " : ", missing ") + info.at("missing").dump() +
                          (chinese ? "，待核对 " : ", unmatched ") + info.at("unmatched").dump();
            session_->log(report + "  " + info.at("path").get<std::string>());
        };
        ui::nextToolbarItem(ui::buttonWidth("Export strings"));
        if (ui::button("Export strings")) exportText(false, {});
        observeWidget("story.locale.export");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(chinese ?
            "导出原文到 Translations。长篇自动分章，日志显示路径。" :
            "Export to Translations. Large projects split automatically. See the log for the path.");
        const char* kit = chinese ? "分章翻译" : "Translation kit";
        ui::nextToolbarItem(ui::buttonWidth(kit));
        if (ui::button(kit)) ImGui::OpenPopup("##localeKit");
        observeWidget("story.locale.kit");
        if (ImGui::BeginPopup("##localeKit")) {
            ImGui::TextDisabled("%s",chinese ? "导出到 Translations 下的新目录" : "Export a new folder in Translations");
            if (ImGui::MenuItem(chinese ? "按章导出原文" : "Source by chapter")) exportText(true, {});
            observeWidget("story.locale.kit.source");
            if (document.contains("localization")) {
                const auto& config = document.at("localization");
                ImGui::Separator();
                ImGui::TextDisabled("%s", chinese ? "保留已有译文并列出待译项" : "Keep translations and list missing keys");
                for (const auto& language : config.at("languages")) {
                    const auto id = language.at("id").get<std::string>();
                    if (id == config.at("source")) continue;
                    const auto name = language.at("name").get<std::string>() + "  (" + id + ")";
                    ImGui::PushID(id.c_str());
                    if (ImGui::MenuItem(name.c_str())) exportText(true, id);
                    observeWidget("story.locale.kit.target." + id);
                    ImGui::PopID();
                }
            }
            ImGui::EndPopup();
        }
        const auto& modules=storySnapshot_.at("modules");
        if (modules.empty()) {
            ui::nextToolbarItem(ui::buttonWidth("Split chapters"));
            if (ui::button("Split chapters")) {
                if (session_->edit("story.source.split")) { storySnapshotRevision_=0; storyError_.clear(); }
                else storyError_=session_->lastError();
            }
            observeWidget("story.source.split");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Create one file per chapter. Existing files are protected. Undo rejoins the story.");
        } else {
            ui::nextToolbarItem(ui::buttonWidth("256 files"));
            ImGui::TextDisabled("%zu files",modules.size());
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                for (const auto& path : modules) ImGui::TextUnformatted(path.get_ref<const std::string&>().c_str());
                ImGui::EndTooltip();
            }
        }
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
        if (session_->playing() || session_->building() || !session_->workbenchPresets().sequence().scene()) {
            storyLayout_.reset();
            ImGui::TextDisabled("Return to Edit with a layered 2D scene to edit the story.");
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
        ImGui::SeparatorText("Chapters");
        for (const auto& chapter : document.at("chapters")) {
            const auto chapterId = chapter.at("id").get<std::string>();
            const auto chapterTitle = chapter.value("title", chapterId);
            if (!ImGui::TreeNodeEx(chapterId.c_str(), ImGuiTreeNodeFlags_DefaultOpen, "%s", chapterTitle.c_str())) continue;
            for (const auto& fragment : chapter.at("scenes")) {
                const auto fragmentTitle = fragment.value("title", fragment.at("id").get<std::string>());
                ImGui::TextDisabled("%s", fragmentTitle.c_str());
                const auto& names=fragment.at("nodes");
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(names.size()));
                while (clipper.Step()) for (int i=clipper.DisplayStart; i<clipper.DisplayEnd; ++i) {
                    const auto& id=names.at(i).get_ref<const std::string&>();
                    if (ImGui::Selectable(id.c_str(),id==storyDraftNode_)) select(id);
                }
            }
            ImGui::TreePop();
        }
        ImGui::Separator();
        if (ui::button("New node", {ui::ButtonVariant::Default})) {
            std::string id = "node-" + std::to_string(nodes.size() + 1);
            while (std::any_of(nodes.begin(), nodes.end(), [&](const auto& item) { return item.at("id") == id; })) id += "-x";
            Json request = {{"id", id}, {"after", storyDraftNode_}, {"text", "New line"},
                            {"preset", current->value("preset", std::string{})}, {"duration", 1.0}};
            if (current->contains("speakerActor")) request["speakerActor"] = current->at("speakerActor");
            else request["speaker"] = current->value("speaker", std::string("Narrator"));
            mutate("insert", std::move(request));
        }
        ImGui::SameLine();
        if (ui::button("Delete node", {ui::ButtonVariant::Default})) mutate("delete", {{"node", storyDraftNode_}});
        ui::nextToolbarItem(ui::buttonWidth("Move to end"));
        if (ui::button("Move to end", {ui::ButtonVariant::Default})) mutate("reorder", {{"node", storyDraftNode_}});
        observeWidget("story.node.crud");
        ImGui::EndChild();

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(std::min(220*dpi_,ImGui::GetContentRegionAvail().x*.5F));
        if (ui::inputText("Search nodes", storyGraphSearch_)) {
            storyGraphState_.search = storyGraphSearch_;
            const auto found = storyGraph_->matches(document,storyGraphSearch_);
            if (!found.empty()) {
                auto id = storyGraph_->find(storyGraphSearch_);
                if (id==ui::noGraphId) id=found.front();
                if (nodes.at(id-1).at("id")!=storyDraftNode_) select(nodes.at(id-1).at("id"));
                storyGraphState_.selectedNode=id;
                storyGraphState_.focus=ui::GraphFocus::Selected;
            }
        }
        observeWidget("story.graph.search");
        ui::nextToolbarItem(ui::buttonWidth("Fit graph"));
        if (ui::button("Fit graph")) storyGraphState_.focus=ui::GraphFocus::FitAll;
        observeWidget("story.graph.fit");
        ui::nextToolbarItem(ui::buttonWidth("Focus line"));
        if (ui::button("Focus line")) {
            storyGraphState_.selectedNode=storyGraph_->find(storyDraftNode_);
            storyGraphState_.focus=ui::GraphFocus::Selected;
        }
        observeWidget("story.graph.focus");
        const auto& graph=storyGraph_->page(document,storyGraph_->find(storyDraftNode_));
        const auto& report=storyGraph_->report();
        if (!report.is_null()) {
            ui::nextToolbarItem(148*dpi_);
            ImGui::TextDisabled("%zu errors   %zu warnings",report.at("errors").get<std::size_t>(),report.at("warnings").get<std::size_t>());
        }
        const auto beforeGraph = storyGraphState_.selectedNode;
        ui::NodeGraphEditHooks graphHooks;
        graphHooks.connect = [&](ui::NodeGraphId from, ui::NodeGraphId output, ui::NodeGraphId to, ui::NodeGraphId) {
            if (from == ui::noGraphId || to == ui::noGraphId || from > nodes.size() || to > nodes.size()) return;
            const auto source = nodes.at(from - 1).at("id").get<std::string>();
            const auto target = nodes.at(to - 1).at("id").get<std::string>();
            const auto& selected = nodes.at(from-1);
            if (output == 1) {
                static_cast<void>(session_->edit("story.node.patch", {{"node", source}, {"field", "next"},
                    {"value", target}}, "story.graph.route"));
                storySnapshotRevision_ = 0;
            }
            else if (output >= 100 && output < 612 && selected.contains("choices")) {
                const auto choiceIndex = static_cast<std::size_t>(output - 100);
                if (choiceIndex < selected.at("choices").size()) {
                    session_->edit("story.node.patch", {{"node", source}, {"field", "choiceNext"},
                        {"choice", choiceIndex}, {"value", target}}, "story.graph.choice");
                    storySnapshotRevision_ = 0;
                }
            }
        };
        const auto graphArea=ImGui::GetContentRegionAvail();
        story::frameTallNode(graph,storyGraphState_,graphArea.y/dpi_);
        storyGraphState_ = ui::NodeGraphCanvas::draw("story.graph.canvas", graph, storyGraphState_, graphArea, graphHooks);
        if (storyGraphState_.selectedNode != ui::noGraphId && storyGraphState_.selectedNode != beforeGraph &&
            storyGraphState_.selectedNode <= nodes.size()) {
            select(nodes.at(storyGraphState_.selectedNode - 1).at("id"));
        }
        observeWidget("story.graph");

        if (current->at("id") != storyDraftNode_) {
            ImGui::EndTable();
            return;
        }
        ImGui::TableNextColumn();
        ImGui::BeginChild("story.inspector");
        ImGui::SeparatorText("Node Inspector");
        ImGui::TextDisabled("%s",storyGraph_->section(storyGraph_->find(storyDraftNode_)).c_str());
        ImGui::Text("Node  %s", storyDraftNode_.c_str());
        if (document.contains("cast") && ImGui::BeginCombo("Speaker actor", current->value("speakerActor", "Narrator").c_str())) {
            for (const auto& actor : document.at("cast").items())
                if (ImGui::Selectable(actor.key().c_str(), current->value("speakerActor", "") == actor.key()))
                    patch("speakerActor", actor.key(), "story.speaker.actor");
            ImGui::EndCombo();
        }
        if (ui::inputText("Speaker", storyDraftSpeaker_)) patch("speaker", storyDraftSpeaker_, "story.speaker");
        observeWidget("story.speaker");
        if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        if (ui::inputTextMultiline("Dialogue", storyDraftText_, {0, 88 * dpi_})) patch("text", storyDraftText_, "story.text");
        observeWidget("story.dialogue");
        if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        const bool choices=current->contains("choices") && !current->at("choices").empty();
        bool ending=current->value("ending",false);
        ImGui::BeginDisabled(current->contains("next") || current->contains("link") || choices);
        if (ImGui::Checkbox("Ending",&ending)) patch("ending",ending);
        observeWidget("story.ending");
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Mark an intentional conclusion after clearing the next node, activity and choices.");
        if (!current->contains("link") && !ending) {
            const auto route=current->value("next","");
            if (ImGui::BeginCombo("Next node",route.empty() ? "None" : route.c_str())) {
                if (ImGui::Selectable("None",route.empty())) patch("next","");
                for (const auto id : storyGraph_->order()) {
                    const auto& target=nodes[id-1].at("id").get_ref<const std::string&>();
                    if (ImGui::Selectable(target.c_str(),route==target)) patch("next",target);
                    if (route==target) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
        if (ImGui::BeginCombo("Expression", storyDraftExpression_.empty() ? "Default" : storyDraftExpression_.c_str())) {
            const auto actor = current->value("speakerActor", std::string{});
            if (document.contains("cast") && document.at("cast").contains(actor)) {
                for (const auto& expression : document.at("cast").at(actor).at("expressions").items())
                    if (ImGui::Selectable(expression.key().c_str(), expression.key() == storyDraftExpression_)) {
                        storyDraftExpression_ = expression.key(); patch("expression", storyDraftExpression_, "story.expression");
                    }
            }
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo("Atmosphere preset", storyDraftPreset_.c_str())) {
            for (const auto& preset : document.at("presets").items())
                if (ImGui::Selectable(preset.key().c_str(), preset.key() == storyDraftPreset_)) {
                    storyDraftPreset_ = preset.key(); patch("preset", storyDraftPreset_, "story.preset");
                }
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo("Workbench Draft", "Bind current lighting draft")) {
            for (const auto& draft : session_->workbenchPresets().draftNames(session_->context()))
                if (ImGui::Selectable(draft.c_str())) mutate("bind-draft", {{"node", storyDraftNode_}, {"draft", draft}});
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo("Theme", storyDraftTheme_.c_str())) {
            for (const auto& theme : document.at("skin").value("themes", Json::array()))
                if (ImGui::Selectable(theme.get<std::string>().c_str(), theme == storyDraftTheme_)) {
                    storyDraftTheme_ = theme; patch("theme", storyDraftTheme_, "story.theme");
                }
            ImGui::EndCombo();
        }
        ImGui::SeparatorText("UI skin editor");
        auto& skin = document.at("skin");
        if (ImGui::BeginCombo("Skin theme", skin.value("theme", "dusk").c_str())) {
            for (const auto& theme : skin.value("themes", Json::array()))
                if (ImGui::Selectable(theme.get<std::string>().c_str(), theme == skin.value("theme", "")))
                    static_cast<void>(session_->edit("skin-patch", {{"field", "theme"}, {"value", theme.get<std::string>()}}, "story.skin.theme"));
            ImGui::EndCombo();
        }
        auto layout = skin.value("layout", Json::object());
        storySkinFontScale_ = static_cast<float>(layout.value("fontScale", 1.0));
        storySkinOpacity_ = static_cast<float>(layout.value("panelOpacity", 1.0));
        const auto factor=[&](const char* name, const char* field, float& v, float lo, float hi) {
            if (!ImGui::SliderFloat(name,&v,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp)) return;
            auto result=session_->edit("story.layout.style",
                {{"field",field},{"expected",layout.value(field,1.)},{"value",v}},std::string("story.skin.")+field);
            if (!result) storyError_=session_->lastError();
            else { storyError_.clear(); storySnapshotRevision_=0; }
        };
        factor("Font scale","fontScale",storySkinFontScale_,.25F,4.F);
        factor("Panel opacity","panelOpacity",storySkinOpacity_,0.F,1.F);
        ImGui::SeparatorText("Cast manager");
        if (document.contains("cast") && !document.at("cast").empty()) {
            if (storyCastId_.empty()) storyCastId_ = document.at("cast").begin().key();
            if (ImGui::BeginCombo("Cast actor", storyCastId_.c_str())) {
                for (const auto& actor : document.at("cast").items())
                    if (ImGui::Selectable(actor.key().c_str(), actor.key() == storyCastId_)) {
                        storyCastId_ = actor.key(); storyCastName_ = actor.value().value("name", actor.key()); storyCastColor_ = actor.value().value("color", "");
                    }
                ImGui::EndCombo();
            }
            const auto& actor = document.at("cast").at(storyCastId_);
            if (storyCastName_.empty()) storyCastName_ = actor.value("name", storyCastId_);
            if (storyCastColor_.empty()) storyCastColor_ = actor.value("color", "");
            if (ui::inputText("Cast name", storyCastName_)) static_cast<void>(session_->edit("cast-patch", {{"id", storyCastId_}, {"field", "name"}, {"value", storyCastName_}}, "story.cast.name"));
            if (ImGui::BeginCombo("Cast color", storyCastColor_.c_str())) {
                for (const auto& color : skin.value("colors", Json::object()).items())
                    if (ImGui::Selectable(color.key().c_str(), color.key() == storyCastColor_)) {
                        storyCastColor_ = color.key();
                        static_cast<void>(session_->edit("cast-patch", {{"id", storyCastId_}, {"field", "color"}, {"value", storyCastColor_}}, "story.cast.color"));
                    }
                ImGui::EndCombo();
            }
            if (ui::button("Duplicate cast", {ui::ButtonVariant::Default})) {
                auto copy = actor;
                const auto id = storyCastId_ + "-copy";
                copy["name"] = storyCastName_ + " Copy";
                static_cast<void>(session_->edit("cast-add", {{"id", id}, {"actor", copy}}));
                storyCastId_ = id;
                storySnapshotRevision_ = 0;
            }
        }
        ImGui::SeparatorText("Global variables");
        if (ui::inputText("Variable name", storyVariableId_)) {}
        if (!storyVariableId_.empty() && ui::button("Add string variable", {ui::ButtonVariant::Default})) {
            static_cast<void>(session_->edit("variable-set", {{"id", storyVariableId_}, {"value", ""}}));
            storyVariableId_.clear(); storySnapshotRevision_ = 0;
        }
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("Transition", &storyDraftTransition_, 0.F, 8.F, "%.2f s"))
            patch("transition", storyDraftTransition_, "story.transition");
        if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");

        if (!storyDraftPoseActor_.empty()) {
            ImGui::SeparatorText("Actor pose");
            if (ImGui::BeginCombo("Actor", storyDraftPoseActor_.c_str())) {
                for (const auto& actor : current->value("actors", Json::array()))
                    if (ImGui::Selectable(actor.value("actor", "").c_str(), actor.value("actor", "") == storyDraftPoseActor_))
                        loadPose(actor);
                ImGui::EndCombo();
            }
            bool poseChanged = false;
            poseChanged |= ImGui::DragFloat("Pose X", &storyDraftPoseX_, 0.5F, -100000.F, 100000.F);
            poseChanged |= ImGui::DragFloat("Pose Y", &storyDraftPoseY_, 0.5F, -100000.F, 100000.F);
            poseChanged |= ImGui::DragFloat("Scale", &storyDraftPoseScale_, 0.01F, 0.01F, 100.F);
            if (poseChanged) session_->edit("story.node.pose.patch", { {"node", storyDraftNode_}, {"actor", storyDraftPoseActor_},
                {"value", {{"offset", {storyDraftPoseX_, storyDraftPoseY_}}, {"scale", storyDraftPoseScale_}}}}, "story.pose");
            if (ImGui::IsItemDeactivatedAfterEdit()) session_->edit("history.end-edit");
        }

        ImGui::SeparatorText("Audio fade");
        if (ui::inputText("Audio entity", storyDraftAudioEntity_)) {
            patch("audioCue", {{"entity", storyDraftAudioEntity_}, {"volume", storyDraftAudioVolume_}, {"fadeSeconds", storyDraftAudioFade_}}, "story.audio");
        }
        bool audioChanged = false;
        audioChanged |= ImGui::SliderFloat("Audio volume", &storyDraftAudioVolume_, 0.F, 1.F);
        audioChanged |= ImGui::SliderFloat("Fade seconds", &storyDraftAudioFade_, 0.F, 10.F);
        if (audioChanged && !storyDraftAudioEntity_.empty())
            patch("audioCue", {{"entity", storyDraftAudioEntity_}, {"volume", storyDraftAudioVolume_}, {"fadeSeconds", storyDraftAudioFade_}}, "story.audio");
        if (!storyDraftAudioEntity_.empty() && ui::button("Remove audio cue", {ui::ButtonVariant::Default})) {
            patch("audioRemove", storyDraftAudioEntity_, "story.audio.remove");
            storySnapshotRevision_ = 0;
        }

        ImGui::SeparatorText("Choices");
        for (std::size_t i = 0; i < storyChoiceDrafts_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const auto& choice = current->at("choices").at(i);
            const auto key = choice.value("id",std::to_string(i+1));
            ImGui::Text("Choice %zu    %s", i + 1, key.c_str());
            const auto patchChoice = [&](const char* field, const Json& value) {
                const auto changed = session_->edit("story.node.patch", {{"node",storyDraftNode_},
                    {"field",field},{"choice",i},{"value",value}}, storyDraftNode_+"."+key+"."+field);
                if (!changed) storyError_ = session_->lastError();
                else { storyError_.clear(); storySnapshotRevision_=0; }
            };
            if (ui::inputText("Text", storyChoiceDrafts_[i])) patchChoice("choiceText", storyChoiceDrafts_[i]);
            if (ui::inputText("Target", storyChoiceTargets_[i])) patchChoice("choiceNext", storyChoiceTargets_[i]);
            if (ui::inputText("when", storyChoiceWhenDrafts_[i])) {
                try { patchChoice("choiceWhen", Json::parse(storyChoiceWhenDrafts_[i])); } catch (...) { storyError_ = "when must be a JSON object"; }
            }
            if (ui::inputText("set", storyChoiceSetDrafts_[i])) {
                try { patchChoice("choiceSet", Json::parse(storyChoiceSetDrafts_[i])); } catch (...) { storyError_ = "set must be a JSON object"; }
            }
            if (ui::button("Remove choice", {ui::ButtonVariant::Default})) {
                static_cast<void>(session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", "choiceRemove"}, {"choice", i}, {"value", Json::object()} }));
                storySnapshotRevision_ = 0;
            }
            ImGui::PopID();
        }
        if (!ending && storyChoiceDrafts_.size() < document.value("choiceSlots", 512u) && ui::button("Add choice", {ui::ButtonVariant::Default})) {
            static_cast<void>(session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", "choiceAdd"},
                {"value", {{"text", "New choice"}, {"next", storyDraftNode_}}}}));
            storySnapshotRevision_ = 0;
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
