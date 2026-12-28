#include "editor/ImGuiEditorLayer.hpp"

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
    const auto refresh = [&] {
        const auto result = session_->edit("story.describe");
        if (!result) {
            storySnapshot_ = {};
            storyError_ = session_->lastError();
            return false;
        }
        storySnapshot_ = result.value;
        storySnapshotRevision_ = session_->context().revision();
        storyError_.clear();
        return true;
    };
    if (storySnapshot_.is_null() || storySnapshotRevision_ != session_->context().revision()) refresh();
    if (storySnapshot_.is_null() || !storySnapshot_.contains("document")) {
        ui::statusText(storyError_.empty() ? "No Story v2 document is bound" : storyError_.c_str(), ui::StatusKind::Warning);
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
    const auto select = [&](const std::string& id) {
        storyDraftNode_ = id;
        storyDraftSpeaker_.clear(); storyDraftText_.clear(); storyDraftExpression_.clear();
        storyDraftPreset_.clear(); storyDraftTheme_.clear(); storyDraftTransition_ = 0;
        storyDraftPoseActor_.clear(); storyDraftPoseX_ = storyDraftPoseY_ = 0; storyDraftPoseScale_ = 1;
        storyDraftAudioEntity_.clear(); storyDraftAudioVolume_ = 1; storyDraftAudioFade_ = 0;
        storyChoiceDrafts_.clear(); storyChoiceTargets_.clear(); storyChoiceWhenDrafts_.clear(); storyChoiceSetDrafts_.clear();
        storyGraphState_.selectedNode = static_cast<ui::NodeGraphId>(std::distance(nodes.begin(),
            std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == id; })) + 1);
        seek(id);
    };
    auto current = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == storyDraftNode_; });
    if (current == nodes.end()) {
        storyDraftNode_ = nodes.front().at("id").get<std::string>();
        current = nodes.begin();
        storyGraphState_.selectedNode = 1;
    }
    if (storyDraftNode_ != current->at("id").get<std::string>()) storyDraftNode_ = current->at("id");
    if (session_->workbenchPresets().sequence().scene() &&
        session_->workbenchPresets().sequence().cursor().id != storyDraftNode_)
        seek(storyDraftNode_);
    if (storyDraftSpeaker_.empty() && storyDraftText_.empty() && storyDraftNode_ == current->at("id")) {
        storyDraftSpeaker_ = nodeSpeaker(document, *current);
        storyDraftText_ = current->value("text", std::string{});
        storyDraftPreset_ = current->value("preset", std::string{});
        storyDraftTheme_ = current->value("theme", document.at("skin").value("theme", std::string{}));
        storyDraftTransition_ = static_cast<float>(current->value("transition", 0.0));
        storyDraftExpression_.clear();
        if (current->contains("actors") && !current->at("actors").empty())
        {
            const auto& actor = current->at("actors").front();
            storyDraftPoseActor_ = actor.value("actor", std::string{});
            storyDraftExpression_ = actor.value("expression", std::string{});
            const auto offset = actor.value("offset", Json::array({0, 0}));
            if (offset.is_array() && offset.size() == 2) { storyDraftPoseX_ = offset[0]; storyDraftPoseY_ = offset[1]; }
            storyDraftPoseScale_ = actor.value("scale", 1.0F);
        }
        storyChoiceDrafts_.clear(); storyChoiceTargets_.clear(); storyChoiceWhenDrafts_.clear(); storyChoiceSetDrafts_.clear();
        for (const auto& choice : current->value("choices", Json::array())) {
            storyChoiceDrafts_.push_back(choice.value("text", std::string{}));
            storyChoiceTargets_.push_back(choice.value("next", choice.value("link", std::string{})));
            storyChoiceWhenDrafts_.push_back(compactJson(choice.value("when", Json::object())));
            storyChoiceSetDrafts_.push_back(compactJson(choice.value("set", Json::object())));
        }
        if (current->contains("audio") && !current->at("audio").empty()) {
            const auto& cue = current->at("audio").front();
            storyDraftAudioEntity_ = cue.value("entity", std::string{});
            storyDraftAudioVolume_ = cue.value("volume", 1.F);
            storyDraftAudioFade_ = cue.value("fadeSeconds", 0.F);
        }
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
        if (ui::button("Play current node", {ui::ButtonVariant::Primary})) {
            if (!session_->playStoryPreview(storyDraftNode_)) storyError_ = session_->lastError();
            else { storyError_.clear(); workspace_.setVisible("workbench-presets", true); }
        }
        observeWidget("story.play-current");
        ImGui::SameLine();
        if (ui::button("Play story", {ui::ButtonVariant::Primary})) static_cast<void>(session_->execute(EditorCommand::Play));
        observeWidget("story.play-story");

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
            if (found != nodes.end()) {
                storyGraphState_.selectedNode = static_cast<ui::NodeGraphId>(std::distance(nodes.begin(), found) + 1);
                storyDraftNode_ = found->at("id");
            }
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
                    storyDraftNode_ = source;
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
        if (ui::inputTextMultiline("Dialogue", storyDraftText_, {0, 88 * dpi_})) patch("text", storyDraftText_, "story.text");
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
                        storyDraftPoseActor_ = actor.value("actor", "");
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
            ImGui::Text("Choice %zu", i + 1);
            if (ui::inputText("Text", storyChoiceDrafts_[i])) patch("choiceText", storyChoiceDrafts_[i], "story.choice.text");
            if (ui::inputText("Target", storyChoiceTargets_[i])) patch("choiceNext", storyChoiceTargets_[i], "story.choice.target");
            if (ui::inputText("when", storyChoiceWhenDrafts_[i])) {
                try { patch("choiceWhen", Json::parse(storyChoiceWhenDrafts_[i]), "story.choice.when"); } catch (...) { storyError_ = "when must be a JSON object"; }
            }
            if (ui::inputText("set", storyChoiceSetDrafts_[i])) {
                try { patch("choiceSet", Json::parse(storyChoiceSetDrafts_[i]), "story.choice.set"); } catch (...) { storyError_ = "set must be a JSON object"; }
            }
            if (ui::button("Remove choice", {ui::ButtonVariant::Default})) {
                static_cast<void>(session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", "choiceRemove"}, {"choice", i}, {"value", Json::object()} }));
                storySnapshotRevision_ = 0;
            }
            ImGui::PopID();
        }
        if (storyChoiceDrafts_.size() < document.value("choiceSlots", 4u) && ui::button("Add choice", {ui::ButtonVariant::Default})) {
            static_cast<void>(session_->edit("story.node.patch", {{"node", storyDraftNode_}, {"field", "choiceAdd"},
                {"value", {{"text", "New choice"}, {"next", storyDraftNode_}}}}));
            storySnapshotRevision_ = 0;
        }
        ImGui::SeparatorText("Story Timeline");
        const auto duration = static_cast<float>(current->value("duration", 1.0));
        storyTimelineCursor_ = std::clamp(storyTimelineCursor_, 0.F, std::max(duration, 0.01F));
        if (ImGui::SliderFloat("Time cursor", &storyTimelineCursor_, 0.F, std::max(duration, 0.01F), "%.2f s"))
            seek(storyDraftNode_, storyTimelineCursor_);
        ImGui::TextDisabled("Tracks %zu · transition %.2f s · audio %zu", current->value("tracks", Json::array()).size(),
                           current->value("transition", 0.0), current->value("audio", Json::array()).size());
        const auto origin = ImGui::GetCursorScreenPos();
        const float width = std::max(100.F, ImGui::GetContentRegionAvail().x);
        const float rowHeight = 18.F * dpi_;
        ImGui::InvisibleButton("story.timeline.canvas", {width, rowHeight * 3.F});
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, {origin.x + width, origin.y + rowHeight * 3.F}, IM_COL32(24, 28, 48, 220));
        auto drawTrack = [&](float y, const char* label, const Json& events, ImU32 color) {
            draw->AddText({origin.x + 4, origin.y + y + 2}, IM_COL32(210, 216, 235, 255), label);
            for (const auto& track : events) {
                const float start = static_cast<float>(track.value("start", 0.0));
                const float end = static_cast<float>(track.value("end", start + .1));
                const float x0 = origin.x + 80 + (width - 84) * start / std::max(duration, .01F);
                const float x1 = origin.x + 80 + (width - 84) * end / std::max(duration, .01F);
                draw->AddRectFilled({x0, origin.y + y + 3}, {std::max(x0 + 3, x1), origin.y + y + rowHeight - 3}, color, 3);
            }
        };
        drawTrack(0, "Camera / pose", current->value("tracks", Json::array()), IM_COL32(105, 160, 238, 230));
        Json transitionEvents = Json::array();
        if (current->contains("transition")) transitionEvents.push_back({{"start", 0}, {"end", current->value("transition", 0.0)}});
        drawTrack(rowHeight, "Transition", transitionEvents, IM_COL32(238, 160, 95, 230));
        drawTrack(rowHeight * 2, "Audio", current->value("audio", Json::array()), IM_COL32(148, 208, 142, 230));
        const float cursorX = origin.x + 80 + (width - 84) * storyTimelineCursor_ / std::max(duration, .01F);
        draw->AddLine({cursorX, origin.y}, {cursorX, origin.y + rowHeight * 3}, IM_COL32(255, 230, 130, 255), 2);
        ImGui::EndTable();
    }
}
} // namespace azurerender
#endif
