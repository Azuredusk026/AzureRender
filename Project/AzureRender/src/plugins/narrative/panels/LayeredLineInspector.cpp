#include "StoryLabels.hpp"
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
    const auto selected=audioEntity_;
    audioEntity_.clear();
    volume_ = 1;
    fade_ = 0;
    if (line.contains("audio") && !line.at("audio").empty()) {
        const auto& cues=line.at("audio");
        const auto found=std::find_if(cues.begin(),cues.end(),[&](const auto& row){return row.value("entity","")==selected;});
        const auto& cue=found==cues.end() ? cues.front() : *found;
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
    if (ImGui::BeginCombo(story::label("Atmosphere preset","氣氛預設"), preset_.c_str())) {
        for (const auto& preset : document.at("presets").items())
            if (ImGui::Selectable(preset.key().c_str(), preset.key() == preset_)) {
                preset_ = preset.key(); edit.patch("preset", preset_, "story.preset");
            }
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo(story::label("Workbench Draft","工作台草稿"), story::label("Bind current lighting draft","綁定目前的光照草稿"))) {
        for (const auto& draft : edit.session.workbenchPresets().draftNames(edit.session.context()))
            if (ImGui::Selectable(draft.c_str())) edit.apply("story.node.bind-draft", {{"node", edit.id}, {"draft", draft}});
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo(story::label("Theme","主題"), theme_.c_str())) {
        for (const auto& theme : document.at("skin").value("themes", Json::array()))
            if (ImGui::Selectable(theme.get<std::string>().c_str(), theme == theme_)) {
                theme_ = theme; edit.patch("theme", theme_, "story.theme");
            }
        ImGui::EndCombo();
    }
    ImGui::SeparatorText(story::label("UI skin editor","介面外觀"));
    auto& skin = document.at("skin");
    if (ImGui::BeginCombo(story::label("Skin theme","外觀主題"), skin.value("theme", "dusk").c_str())) {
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
    factor(story::label("Font scale","字體縮放"),"fontScale",font,.25F,4.F);
    factor(story::label("Panel opacity","面板不透明度"),"panelOpacity",opacity,0.F,1.F);
    drawCast(edit,document);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat(story::label("Transition","轉場"), &transition_, 0.F, 8.F, "%.2f s"))
        edit.patch("transition", transition_, "story.transition");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    if (!actor.empty()) drawPose(edit,document,line);
    drawCues(edit,line);
}

void LayeredLineInspector::drawCast(const NodeEdit& edit,const Json& document) {
    const auto& skin=document.at("skin");
    ImGui::SeparatorText(story::label("Cast manager","角色管理"));
    if (document.contains("cast") && !document.at("cast").empty()) {
        if (ImGui::BeginCombo(story::label("Cast actor","角色"), castId.c_str())) {
            for (const auto& [key,entry] : document.at("cast").items())
                if (ImGui::Selectable(key.c_str(), key == castId)) {
                    castId=key;
                    castName_=entry.value("name",key);
                    castColor_=entry.value("color","");
                }
            ImGui::EndCombo();
        }
        if (ui::inputText(story::label("Cast name","角色名稱"), castName_))
            edit.apply("cast-patch", {{"id",castId},{"field","name"},{"value",castName_}}, "story.cast.name");
        edit.ui.observe("story.cast.name");
        if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        if (skin.contains("colors") && ImGui::BeginCombo(story::label("Cast color","角色顏色"), castColor_.c_str())) {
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
    ImGui::SeparatorText(story::label("Actor pose","角色姿勢"));
    if (ImGui::BeginCombo(story::label("Actor","演員"), actor.c_str())) {
        for (const auto& item : line.value("actors", Json::array()))
            if (ImGui::Selectable(item.value("actor", "").c_str(), item.value("actor", "") == actor))
                selectPose(item);
        ImGui::EndCombo();
    }
    if (ImGui::BeginCombo(story::label("Expression","表情"), expression_.c_str())) {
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
    poseChanged |= ImGui::DragFloat(story::label("Pose X","姿勢 X"), &x_, 0.5F, -100000.F, 100000.F);
    poseChanged |= ImGui::DragFloat(story::label("Pose Y","姿勢 Y"), &y_, 0.5F, -100000.F, 100000.F);
    poseChanged |= ImGui::DragFloat(story::label("Scale","縮放"), &scale_, 0.01F, 0.01F, 100.F);
    if (poseChanged) edit.apply("story.node.pose.patch", { {"node", edit.id}, {"actor", actor},
        {"value", {{"offset", {x_, y_}}, {"scale", scale_}}}}, "story.pose");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
}

void LayeredLineInspector::drawCues(const NodeEdit& edit,const Json& line) {
    ImGui::SeparatorText(story::label("Audio fade","音訊淡化"));
    if (ImGui::BeginCombo(story::label("Audio Source","音訊來源"),audioEntity_.empty() ? story::label("Choose an Audio Source…","選擇音訊來源…") : audioEntity_.c_str())) {
        const auto& context=edit.session.context();
        std::size_t index=0;
        for (const auto& node : context.scene().nodes) {
            const auto data=context.componentData(node.id,"azure.audio-source");
            if (!data.is_object() || !data.value("enabled",true) || data.value("asset","").empty()) continue;
            const auto asset=data.at("asset").get<std::string>();
            try { static_cast<void>(context.assets().resolveReference(asset)); }
            catch (const std::exception&) { continue; }
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::Selectable((node.id+"  ·  "+asset).c_str(),node.id==audioEntity_)) {
                const auto cues=line.value("audio",Json::array());
                const auto found=std::find_if(cues.begin(),cues.end(),[&](const auto& row){
                    return row.value("entity","")==node.id;
                });
                if (found!=cues.end()) {
                    audioEntity_=node.id;
                    volume_=found->value("volume",1.F);
                    fade_=found->value("fadeSeconds",0.F);
                } else if (edit.patch("audioCue",{{"entity",node.id},{"volume",volume_},{"fadeSeconds",fade_}})) {
                    audioEntity_=node.id;
                }
            }
            if (ImGui::IsItemVisible()) edit.ui.observe("story.audio.option."+std::to_string(index));
            ++index;
            ImGui::PopID();
        }
        if (!index) ImGui::TextDisabled(story::label("No Audio Source is available in this scene.","場景中沒有可用的音訊來源。"));
        ImGui::EndCombo();
    }
    edit.ui.observe("story.audio.entity");
    ImGui::BeginDisabled(audioEntity_.empty());
    bool audioChanged = false;
    audioChanged |= ImGui::SliderFloat(story::label("Audio volume","音量"), &volume_, 0.F, 1.F);
    audioChanged |= ImGui::SliderFloat(story::label("Fade seconds","淡化秒數"), &fade_, 0.F, 10.F);
    if (audioChanged && !audioEntity_.empty())
        edit.patch("audioCue", {{"entity", audioEntity_}, {"volume", volume_}, {"fadeSeconds", fade_}}, "story.audio");
    if (ui::button(story::label("Remove Audio Event","移除音訊事件"), {ui::ButtonVariant::Default}))
        edit.patch("audioRemove", audioEntity_, "story.audio.remove");
    edit.ui.observe("story.audio.remove");
    ImGui::EndDisabled();
}

} // namespace azurerender::story
