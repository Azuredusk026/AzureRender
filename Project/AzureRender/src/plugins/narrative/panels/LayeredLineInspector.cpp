#include "StoryLineInspector.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>

namespace azurerender::story {

void LayeredLineInspector::selectPose(const Json& pose) {
    actor = pose.value("actor", std::string{});
    expression_ = pose.value("expression", std::string{});
    const auto offset = pose.value("offset", Json::array({0, 0}));
    x_ = y_ = 0;
    if (offset.is_array() && offset.size() == 2) {
        x_ = offset[0];
        y_ = offset[1];
    }
    scale_ = pose.value("scale", 1.0F);
}

void LayeredLineInspector::load(const Json& document, const Json& line) {
    preset_ = line.value("preset", std::string{});
    theme_ = line.value("theme", document.at("skin").value("theme", std::string{}));
    transition_ = static_cast<float>(line.value("transition", 0.0));
    if (line.contains("actors") && !line.at("actors").empty()) {
        const auto& actors = line.at("actors");
        const auto found = std::find_if(actors.begin(), actors.end(), [&](const auto& row) {
            return row.value("actor", "") == actor;
        });
        selectPose(found == actors.end() ? actors.front() : *found);
    } else selectPose(Json::object());
    audioEntity_.clear();
    volume_ = 1;
    fade_ = 0;
    if (line.contains("audio") && !line.at("audio").empty()) {
        const auto& cue = line.at("audio").front();
        audioEntity_ = cue.value("entity", std::string{});
        volume_ = cue.value("volume", 1.F);
        fade_ = cue.value("fadeSeconds", 0.F);
    }
    if (document.contains("cast") && !document.at("cast").empty()) {
        const auto& cast=document.at("cast");
        if (!cast.contains(castId)) castId=cast.begin().key();
        castName_=cast.at(castId).value("name",castId);
        castColor_=cast.at(castId).value("color","");
    }
}

void LayeredLineInspector::draw(const NodeEdit& edit,const Json& document,const Json& line) {
    if (ImGui::BeginCombo("Atmosphere preset", preset_.c_str())) {
        for (const auto& preset : document.at("presets").items())
            if (ImGui::Selectable(preset.key().c_str(), preset.key() == preset_)) {
                preset_ = preset.key(); edit.patch("preset", preset_, "story.preset");
            }
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo("Workbench Draft", "Bind current lighting draft")) {
        for (const auto& draft : edit.session.workbenchPresets().draftNames(edit.session.context()))
            if (ImGui::Selectable(draft.c_str())) edit.apply("story.node.bind-draft", {{"node", edit.id}, {"draft", draft}});
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo("Theme", theme_.c_str())) {
        for (const auto& theme : document.at("skin").value("themes", Json::array()))
            if (ImGui::Selectable(theme.get<std::string>().c_str(), theme == theme_)) {
                theme_ = theme; edit.patch("theme", theme_, "story.theme");
            }
        ImGui::EndCombo();
    }
    ImGui::SeparatorText("UI skin editor");
    auto& skin = document.at("skin");
    if (ImGui::BeginCombo("Skin theme", skin.value("theme", "dusk").c_str())) {
        for (const auto& theme : skin.value("themes", Json::array()))
            if (ImGui::Selectable(theme.get<std::string>().c_str(), theme == skin.value("theme", "")))
                edit.apply("skin-patch", {{"field","theme"},{"value",theme}}, "story.skin.theme");
        ImGui::EndCombo();
    }
    auto layout = skin.value("layout", Json::object());
    float font=layout.value("fontScale",1.F);
    float opacity=layout.value("panelOpacity",1.F);
    const auto factor=[&](const char* name, const char* field, float& v, float lo, float hi) {
        if (!ImGui::SliderFloat(name,&v,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp)) return;
        edit.apply("story.layout.style",{{"field",field},{"expected",layout.value(field,1.)},{"value",v}},
                   std::string("story.skin.")+field);
    };
    factor("Font scale","fontScale",font,.25F,4.F);
    factor("Panel opacity","panelOpacity",opacity,0.F,1.F);
    drawCast(edit,document);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("Transition", &transition_, 0.F, 8.F, "%.2f s"))
        edit.patch("transition", transition_, "story.transition");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    if (!actor.empty()) drawPose(edit,document,line);
    drawCues(edit);
}

void LayeredLineInspector::drawCast(const NodeEdit& edit,const Json& document) {
    const auto& skin=document.at("skin");
    ImGui::SeparatorText("Cast manager");
    if (document.contains("cast") && !document.at("cast").empty()) {
        if (ImGui::BeginCombo("Cast actor", castId.c_str())) {
            for (const auto& [key,entry] : document.at("cast").items())
                if (ImGui::Selectable(key.c_str(), key == castId)) {
                    castId=key;
                    castName_=entry.value("name",key);
                    castColor_=entry.value("color","");
                }
            ImGui::EndCombo();
        }
        if (ui::inputText("Cast name", castName_))
            edit.apply("cast-patch", {{"id",castId},{"field","name"},{"value",castName_}}, "story.cast.name");
        edit.ui.observe("story.cast.name");
        if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        if (skin.contains("colors") && ImGui::BeginCombo("Cast color", castColor_.c_str())) {
            for (const auto& color : skin.at("colors").items())
                if (ImGui::Selectable(color.key().c_str(), color.key() == castColor_)) {
                    castColor_ = color.key();
                    edit.apply("cast-patch", {{"id",castId},{"field","color"},{"value",castColor_}}, "story.cast.color");
                }
            ImGui::EndCombo();
        }
    }
}

void LayeredLineInspector::drawPose(const NodeEdit& edit,const Json& document,const Json& line) {
    ImGui::SeparatorText("Actor pose");
    if (ImGui::BeginCombo("Actor", actor.c_str())) {
        for (const auto& item : line.value("actors", Json::array()))
            if (ImGui::Selectable(item.value("actor", "").c_str(), item.value("actor", "") == actor))
                selectPose(item);
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo("Expression", expression_.c_str())) {
        const auto& descriptor=document.at("cast").at(actor);
        for (const auto& expression : descriptor.at("expressions").items()) {
            if (ImGui::Selectable(expression.key().c_str(), expression.key() == expression_)) {
                if (edit.apply("story.node.patch", {{"node",edit.id},{"field","expression"},
                                    {"actor",actor},{"value",expression.key()}}))
                    expression_=expression.key();
            }
        }
        ImGui::EndCombo();
    }
    bool poseChanged = false;
    poseChanged |= ImGui::DragFloat("Pose X", &x_, 0.5F, -100000.F, 100000.F);
    poseChanged |= ImGui::DragFloat("Pose Y", &y_, 0.5F, -100000.F, 100000.F);
    poseChanged |= ImGui::DragFloat("Scale", &scale_, 0.01F, 0.01F, 100.F);
    if (poseChanged) edit.apply("story.node.pose.patch", { {"node", edit.id}, {"actor", actor},
        {"value", {{"offset", {x_, y_}}, {"scale", scale_}}}}, "story.pose");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
}

void LayeredLineInspector::drawCues(const NodeEdit& edit) {
    ImGui::SeparatorText("Audio fade");
    if (ui::inputText("Audio entity", audioEntity_)) {
        edit.patch("audioCue", {{"entity", audioEntity_}, {"volume", volume_}, {"fadeSeconds", fade_}}, "story.audio");
    }
    bool audioChanged = false;
    audioChanged |= ImGui::SliderFloat("Audio volume", &volume_, 0.F, 1.F);
    audioChanged |= ImGui::SliderFloat("Fade seconds", &fade_, 0.F, 10.F);
    if (audioChanged && !audioEntity_.empty())
        edit.patch("audioCue", {{"entity", audioEntity_}, {"volume", volume_}, {"fadeSeconds", fade_}}, "story.audio");
    if (!audioEntity_.empty() && ui::button("Remove audio cue", {ui::ButtonVariant::Default})) {
        edit.patch("audioRemove", audioEntity_, "story.audio.remove");
    }
}

} // namespace azurerender::story
