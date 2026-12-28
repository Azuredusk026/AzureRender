#include "editor/ImGuiEditorLayer.hpp"
#include "editor/story/StorySourceSession.hpp"

#include "ui/Containers.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace azurerender {
namespace {
using Json = nlohmann::json;

std::string nodeSpeaker(const Json& document, const Json& node) {
    if (node.contains("speaker")) return node.at("speaker").get<std::string>();
    if (node.contains("speakerActor") && document.contains("cast") && document.at("cast").contains(node.at("speakerActor")))
        return document.at("cast").at(node.at("speakerActor")).value("name", node.at("speakerActor").get<std::string>());
    return {};
}

std::string compactJson(const Json& value) {
    return value.is_object() && value.empty() ? "" : value.dump();
}

std::string choiceLabel(const Json& choice) {
    std::string label = choice.value("text", std::string("choice"));
    if (choice.contains("when")) label += "  when " + compactJson(choice.at("when"));
    if (choice.contains("set")) label += "  set " + compactJson(choice.at("set"));
    return label;
}

ui::NodeGraphViewData makeGraph(const Json& document) {
    ui::NodeGraphViewData graph;
    const auto& nodes = document.at("nodes");
    std::map<std::string, ui::NodeGraphId> ids;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto id = static_cast<ui::NodeGraphId>(i + 1);
        ids.emplace(nodes.at(i).at("id").get<std::string>(), id);
        const auto& node = nodes.at(i);
        ui::NodeGraphNode card;
        card.id = id;
        card.title = node.at("id").get<std::string>();
        card.type = node.value("fragment", node.value("chapter", "story"));
        card.badge = nodeSpeaker(document, node);
        card.tone = node.contains("choices") ? ui::GraphTone::Amber : ui::GraphTone::Accent;
        if ((node.contains("next") && !ids.count(node.at("next").get<std::string>())) ||
            (node.contains("choices") && std::any_of(node.at("choices").begin(), node.at("choices").end(),
                [&](const auto& choice) { return choice.contains("next") && !ids.count(choice.at("next").get<std::string>()); })))
            card.tone = ui::GraphTone::Rose;
        card.inputs.push_back({1, "target"});
        if (node.contains("next")) card.outputs.push_back({1, "next"});
        if (node.contains("link")) card.outputs.push_back({2, "link " + node.at("link").get<std::string>()});
        if (node.contains("choices")) {
            for (std::size_t choiceIndex = 0; choiceIndex < node.at("choices").size(); ++choiceIndex)
                card.outputs.push_back({static_cast<ui::NodeGraphId>(100 + choiceIndex), choiceLabel(node.at("choices").at(choiceIndex))});
        }
        graph.nodes.push_back(std::move(card));
    }
    std::map<std::string, std::size_t> indices;
    for (std::size_t i = 0; i < nodes.size(); ++i) indices.emplace(nodes.at(i).at("id"), i);
    std::uint32_t edgeId = 1000;
    std::set<std::string> incoming;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto add = [&](const Json& route, ui::NodeGraphId resource) {
            const auto target = route.value("next", std::string{});
            if (target.empty() || !ids.count(target)) return;
            incoming.insert(target);
            graph.edges.push_back({edgeId++, static_cast<ui::NodeGraphId>(i + 1), ids.at(target), resource,
                                   ui::GraphEdgeStyle::Explicit, indices.at(target) <= i});
        };
        const auto& node = nodes.at(i);
        if (node.contains("next")) add(node, 1);
        if (node.contains("choices")) for (std::size_t choiceIndex = 0; choiceIndex < node.at("choices").size(); ++choiceIndex)
            add(node.at("choices").at(choiceIndex), static_cast<ui::NodeGraphId>(100 + choiceIndex));
    }
    const auto start = document.value("start", std::string{});
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes.at(i).at("id") != start && !incoming.count(nodes.at(i).at("id").get<std::string>()))
            graph.nodes.at(i).tone = ui::GraphTone::Rose;
    std::map<std::string, std::vector<ui::NodeGraphId>> groups;
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes.at(i).contains("chapter")) groups[nodes.at(i).at("chapter")].push_back(static_cast<ui::NodeGraphId>(i + 1));
    std::uint32_t groupId = 50000;
    for (const auto& [chapter, members] : groups)
        graph.groups.push_back({groupId++, chapter, ui::GraphTone::Violet, members});
    return graph;
}

} // namespace

void ImGuiEditorLayer::drawStoryWritingPanel() {
    using Json = nlohmann::json;
    if (storyDocumentId_ != session_->context().documentId()) {
        storyDocumentId_ = session_->context().documentId();
        storySnapshot_ = nullptr;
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
        !storyTimeline_.scrubbing && !storyTimeline_.preview && storyHotspot_.drag < 0;
    if (idle && source.watching() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput)
        source.poll(std::chrono::steady_clock::now());
    bool refreshed = false;
    const auto refresh = [&] {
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
        if (storySnapshot_.contains("document")) ImGui::TextDisabled("Use Workbench to inspect a Story v1 sequence");
        else if (storyError_.empty()) ImGui::TextDisabled("No Story v2 document is bound");
        else ui::statusText(storyError_.c_str(), ui::StatusKind::Error);
        reload();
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
        storyGraphState_.selectedNode = static_cast<ui::NodeGraphId>(std::distance(nodes.begin(),
            std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == id; })) + 1);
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
        storyDraftSpeaker_ = nodeSpeaker(document, *current);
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
        ui::nextToolbarItem(ui::buttonWidth("Export strings"));
        if (ui::button("Export strings")) {
            const auto result = session_->edit("story.locale.export");
            if (result) {
                storyError_.clear();
                session_->log("Exported story strings to " + result.value.at("path").get<std::string>());
            } else storyError_=session_->lastError();
        }
        observeWidget("story.locale.export");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Export to Translations. The log shows the file path.");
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
            ImGui::TextDisabled("Return to Edit with a layered 2D scene to edit the story.");
            return;
        }
        if (storyMode_ == StoryMode::Timeline) drawStoryTimeline(document, *current);
        else if (storyMode_ == StoryMode::Explore) drawStoryHotspots(document);
        if (!storyError_.empty()) ui::statusText(storyError_.c_str(), ui::StatusKind::Error);
        return;
    }
    if (!storyError_.empty()) ui::statusText(storyError_.c_str(), ui::StatusKind::Error);

    if (ImGui::BeginTable("story.writing.columns", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Outline", ImGuiTableColumnFlags_WidthFixed, 220 * dpi_);
        ImGui::TableSetupColumn("Story Graph", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 310 * dpi_);

        ImGui::TableNextColumn();
        ImGui::SeparatorText("Chapters");
        for (const auto& chapter : document.value("chapters", Json::array())) {
            const auto chapterId = chapter.at("id").get<std::string>();
            const auto chapterTitle = chapter.value("title", chapterId);
            if (!ImGui::TreeNodeEx(chapterId.c_str(), ImGuiTreeNodeFlags_DefaultOpen, "%s", chapterTitle.c_str())) continue;
            for (const auto& fragment : chapter.value("scenes", Json::array())) {
                const auto fragmentTitle = fragment.value("title", fragment.at("id").get<std::string>());
                ImGui::TextDisabled("%s", fragmentTitle.c_str());
                for (const auto& idValue : fragment.value("nodes", Json::array())) {
                    const auto id = idValue.get<std::string>();
                    const bool selected = id == storyDraftNode_;
                    if (ImGui::Selectable(id.c_str(), selected)) select(id);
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
        ImGui::SameLine();
        if (ui::button("Move to end", {ui::ButtonVariant::Default})) mutate("reorder", {{"node", storyDraftNode_}});
        observeWidget("story.node.crud");

        ImGui::TableNextColumn();
        ImGui::SeparatorText("Graph tools");
        if (ui::inputText("Search nodes", storyGraphSearch_)) {
            storyGraphState_.search = storyGraphSearch_;
            const auto found = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) {
                const auto id = node.at("id").get<std::string>();
                return storyGraphSearch_.empty() || id.find(storyGraphSearch_) != std::string::npos ||
                       nodeSpeaker(document, node).find(storyGraphSearch_) != std::string::npos ||
                       node.value("text", std::string{}).find(storyGraphSearch_) != std::string::npos;
            });
            if (found != nodes.end() && found->at("id") != storyDraftNode_)
                select(found->at("id").get<std::string>());
        }
        std::size_t diagnostics = 0;
        for (const auto& node : nodes) {
            if (node.contains("next") && std::none_of(nodes.begin(), nodes.end(), [&](const auto& target) { return target.at("id") == node.at("next"); })) ++diagnostics;
            for (const auto& choice : node.value("choices", Json::array()))
                if (choice.contains("next") && std::none_of(nodes.begin(), nodes.end(), [&](const auto& target) { return target.at("id") == choice.at("next"); })) ++diagnostics;
        }
        if (diagnostics) ui::statusText((std::to_string(diagnostics) + " broken route(s)").c_str(), ui::StatusKind::Error);
        else ui::statusText("Graph routes valid", ui::StatusKind::Success);
        const auto graph = makeGraph(document);
        const auto beforeGraph = storyGraphState_.selectedNode;
        ui::NodeGraphEditHooks graphHooks;
        graphHooks.connect = [&](ui::NodeGraphId from, ui::NodeGraphId output, ui::NodeGraphId to, ui::NodeGraphId) {
            if (from == ui::noGraphId || to == ui::noGraphId || from > nodes.size() || to > nodes.size()) return;
            const auto source = nodes.at(from - 1).at("id").get<std::string>();
            const auto target = nodes.at(to - 1).at("id").get<std::string>();
            const auto selected = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == source; });
            if (selected == nodes.end()) return;
            if (output == 1) {
                static_cast<void>(session_->edit("story.node.patch", {{"node", source}, {"field", "next"},
                    {"value", target}}, "story.graph.route"));
                storySnapshotRevision_ = 0;
            }
            else if (output >= 100) {
                const auto choiceIndex = static_cast<std::size_t>(output - 100);
                if (choiceIndex < selected->value("choices", Json::array()).size()) {
                    session_->edit("story.node.patch", {{"node", source}, {"field", "choiceNext"},
                        {"choice", choiceIndex}, {"value", target}}, "story.graph.choice");
                    storySnapshotRevision_ = 0;
                }
            }
        };
        storyGraphState_ = ui::NodeGraphCanvas::draw("story.graph.canvas", graph, storyGraphState_, ImGui::GetContentRegionAvail(), graphHooks);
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
        ImGui::SeparatorText("Node Inspector");
        ImGui::TextDisabled("%s  ·  %s", current->value("chapter", "story").c_str(),
                           current->value("fragment", "sequence").c_str());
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
        bool skinChanged = ImGui::SliderFloat("Font scale", &storySkinFontScale_, .25F, 4.F) ||
                           ImGui::SliderFloat("Panel opacity", &storySkinOpacity_, 0.F, 1.F);
        if (skinChanged) {
            layout["fontScale"] = storySkinFontScale_;
            layout["panelOpacity"] = storySkinOpacity_;
            static_cast<void>(session_->edit("skin-patch", {{"field", "layout"}, {"value", layout}}, "story.skin.layout"));
        }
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
        if (storyChoiceDrafts_.size() < document.value("choiceSlots", 512u) && ui::button("Add choice", {ui::ButtonVariant::Default})) {
            static_cast<void>(session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", "choiceAdd"},
                {"value", {{"text", "New choice"}, {"next", storyDraftNode_}}}}));
            storySnapshotRevision_ = 0;
        }
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
