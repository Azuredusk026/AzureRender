#include "StoryControls.hpp"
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
    ImGui::SeparatorText(label("Stage","舞台"));
    {
        PropertyTable stage("story.stage");
        stage.row(label("Atmosphere","氣氛"),[&] {
            if (ImGui::BeginCombo("##preset",preset_.c_str())) {
                for (const auto& preset : document.at("presets").items())
                    if (ImGui::Selectable(preset.key().c_str(),preset.key()==preset_)) {
                        preset_=preset.key();
                        edit.patch("preset",preset_,"story.preset");
                    }
                ImGui::EndCombo();
            }
            hint(label("Select an atmosphere preset for this line.","為此句選取氣氛預設。"));
        });
        stage.row(label("Lighting","光照"),[&] {
            if (ImGui::BeginCombo("##lighting",label("Choose Lighting Draft…","選取光照草稿…"))) {
                const auto drafts=edit.session.workbenchPresets().draftNames(edit.session.context());
                if (drafts.empty()) ImGui::TextDisabled("%s",label("Create a lighting draft in Workbench.","請在工作台建立光照草稿。"));
                for (const auto& draft : drafts)
                    if (ImGui::Selectable(draft.c_str()))
                        edit.apply("story.node.bind-draft",{{"node",edit.id},{"draft",draft}});
                ImGui::EndCombo();
            }
            hint(label("Bind a Workbench lighting draft to this line.","將工作台的光照草稿綁定到此對話。"));
        });
        stage.row(label("Line Theme","本句主題"),[&] {
            if (ImGui::BeginCombo("##theme",theme_.c_str())) {
                for (const auto& theme : document.at("skin").value("themes",Json::array()))
                    if (ImGui::Selectable(theme.get<std::string>().c_str(),theme==theme_)) {
                        theme_=theme;
                        edit.patch("theme",theme_,"story.theme");
                    }
                ImGui::EndCombo();
            }
            hint(label("Override the interface theme for this line.","覆寫此句的介面主題。"));
        });
        stage.row(label("Transition","轉場"),[&] {
            if (ImGui::SliderFloat("##transition",&transition_,0.F,8.F,"%.2f s",ImGuiSliderFlags_AlwaysClamp))
                edit.patch("transition",transition_,"story.transition");
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        });
    }
    ImGui::SeparatorText(label("Interface","介面外觀"));
    const auto& skin=document.at("skin");
    {
        PropertyTable style("story.skin");
        style.row(label("Default Theme","預設主題"),[&] {
            if (ImGui::BeginCombo("##theme",skin.value("theme","dusk").c_str())) {
                for (const auto& theme : skin.value("themes",Json::array()))
                    if (ImGui::Selectable(theme.get<std::string>().c_str(),theme==skin.value("theme","")))
                        edit.apply("skin-patch",{{"field","theme"},{"value",theme}},"story.skin.theme");
                ImGui::EndCombo();
            }
            hint(label("Set the default interface theme for the story.","設定整個故事的預設介面主題。"));
        });
        const auto layout=skin.value("layout",Json::object());
        const auto factor=[&](const char* name,const char* field,float lo,float hi) {
            style.row(name,[&] {
                float value=layout.value(field,1.F);
                if (ImGui::SliderFloat("##value",&value,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                    edit.apply("story.layout.style",{{"field",field},{"expected",layout.value(field,1.)},{"value",value}},
                               std::string("story.skin.")+field);
                if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
            });
        };
        factor(label("Font Scale","字體縮放"),"fontScale",.25F,4.F);
        factor(label("Opacity","面板不透明度"),"panelOpacity",0.F,1.F);
    }
    drawCast(edit,document);
    if (!actor.empty()) drawPose(edit,document,line);
    drawCues(edit,line);
}

void LayeredLineInspector::drawCast(const NodeEdit& edit,const Json& document) {
    if (!document.contains("cast") || document.at("cast").empty()) return;
    const auto& skin=document.at("skin");
    ImGui::SeparatorText(label("Cast","角色"));
    PropertyTable cast("story.cast");
    cast.row(label("Character","角色"),[&] {
        if (ImGui::BeginCombo("##actor",castId.c_str())) {
            for (const auto& [key,entry] : document.at("cast").items())
                if (ImGui::Selectable(key.c_str(),key==castId)) {
                    castId=key;
                    castName_=entry.value("name",key);
                    castColor_=entry.value("color","");
                }
            ImGui::EndCombo();
        }
    });
    cast.row(label("Name","名稱"),[&] {
        if (ui::inputText("##name",castName_))
            edit.apply("cast-patch",{{"id",castId},{"field","name"},{"value",castName_}},"story.cast.name");
        edit.ui.observe("story.cast.name");
        if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    });
    if (skin.contains("colors")) cast.row(label("Color","顏色"),[&] {
        if (ImGui::BeginCombo("##color",castColor_.c_str())) {
            for (const auto& color : skin.at("colors").items())
                if (ImGui::Selectable(color.key().c_str(),color.key()==castColor_)) {
                    castColor_=color.key();
                    edit.apply("cast-patch",{{"id",castId},{"field","color"},{"value",castColor_}},"story.cast.color");
                }
            ImGui::EndCombo();
        }
    });
}

void LayeredLineInspector::drawPose(const NodeEdit& edit,const Json& document,const Json& line) {
    ImGui::SeparatorText(label("Actor Pose","角色姿勢"));
    PropertyTable pose("story.pose");
    pose.row(label("Actor","角色"),[&] {
        if (ImGui::BeginCombo("##actor",actor.c_str())) {
            for (const auto& item : line.value("actors",Json::array()))
                if (ImGui::Selectable(item.value("actor","").c_str(),item.value("actor","")==actor))
                    selectPose(item);
            ImGui::EndCombo();
        }
    });
    pose.row(label("Expression","表情"),[&] {
        if (ImGui::BeginCombo("##expression",expression_.c_str())) {
            const auto& descriptor=document.at("cast").at(actor);
            for (const auto& expression : descriptor.at("expressions").items())
                if (ImGui::Selectable(expression.key().c_str(),expression.key()==expression_) &&
                    edit.apply("story.node.patch",{{"node",edit.id},{"field","expression"},
                               {"actor",actor},{"value",expression.key()}})) expression_=expression.key();
            ImGui::EndCombo();
        }
    });
    const auto drag=[&](const char* name,float& value,float speed,float low,float high) {
        pose.row(name,[&] {
            if (ImGui::DragFloat("##pose",&value,speed,low,high,"%.2f",ImGuiSliderFlags_AlwaysClamp))
                edit.apply("story.node.pose.patch",{{"node",edit.id},{"actor",actor},
                    {"value",{{"offset",{x_,y_}},{"scale",scale_}}}},"story.pose");
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        });
    };
    drag(label("Offset X","水平偏移"),x_,.5F,-100000.F,100000.F);
    drag(label("Offset Y","垂直偏移"),y_,.5F,-100000.F,100000.F);
    drag(label("Scale","縮放"),scale_,.01F,.01F,100.F);
}

void LayeredLineInspector::drawCues(const NodeEdit& edit,const Json& line) {
    ImGui::SeparatorText(label("Audio","音訊"));
    PropertyTable audio("story.audio");
    audio.row(label("Source","音訊來源"),[&] {
        if (ImGui::BeginCombo("##source",audioEntity_.empty() ? label("Choose Source…","選擇音訊來源…") : audioEntity_.c_str())) {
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
        hint(label("Select an existing audio event or add an Audio Source.","選取音訊事件或新增音訊來源。"));
    });
    ui::ScopedDisabled disabled(audioEntity_.empty(),label("Choose an Audio Source first.","請先選取音訊來源。"));
    const auto slider=[&](const char* title,float& value,float limit,const char* format) {
        audio.row(title,[&] {
            if (ImGui::SliderFloat("##audio",&value,0.F,limit,format,ImGuiSliderFlags_AlwaysClamp))
                edit.patch("audioCue",{{"entity",audioEntity_},{"volume",volume_},{"fadeSeconds",fade_}},"story.audio");
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        });
    };
    slider(label("Volume","音量"),volume_,1.F,"%.2f");
    slider(label("Fade","淡化時間"),fade_,10.F,"%.2f s");
    audio.row(label("Event","事件"),[&] {
        if (ui::button(label("Remove Audio Event","移除音訊事件"),{ui::ButtonVariant::Default,false,false,
                label("Remove the selected event from this line.","從此對話移除所選音訊事件。"),{-1,0}}))
            edit.patch("audioRemove",audioEntity_,"story.audio.remove");
        edit.ui.observe("story.audio.remove");
    });
}
} // namespace azurerender::story
