#include "StoryLabels.hpp"
#include "StoryTimelineFrame.hpp"
#include "assets/Layered2DState.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::story::timeline {
namespace {
struct Properties {
    Json& draft;
    const ObserveField& observe;
    void scalar(const char* field,const char* label,double fallback,double low,double high) const {
        double v=draft.value(field,fallback);
        if (ImGui::InputDouble(label,&v,.01,.1,"%.3f")) draft[field]=std::clamp(v,low,high);
        observe(field);
    }
    void combo(const char* field,const char* label,const std::vector<std::string>& choices,
               const std::string& fallback={}) const {
        const auto value=draft.value(field,fallback);
        if (ImGui::BeginCombo(label,value.c_str())) {
            for (const auto& option : choices) {
                if (ImGui::Selectable(option.c_str(),option==value)) draft[field]=option;
                observe(std::string(field)+"."+option);
            }
            ImGui::EndCombo();
        }
        observe(field);
    }
    void offset() const {
        for (int i=0;i<2;++i) {
            double v=draft.at("offset").at(i);
            if (ImGui::InputDouble(i ? "Y" : "X",&v,1,10,"%.2f"))
                draft["offset"][i]=std::clamp(v,-100000.,100000.);
            observe(i ? "y" : "x");
        }
    }
};

std::string xy(const Json& key) {
    const auto& v=key.at("offset");
    return std::to_string(std::lround(v.at(0).get<double>()))+", "+
           std::to_string(std::lround(v.at(1).get<double>()));
}

void transition(const Properties& p,const std::vector<std::string>& rules) {
    std::vector<std::string> modes;
    for (auto name : Layered2DTransition::names)
        if (name!="wipe" || !rules.empty()) modes.emplace_back(name);
    p.combo("kind",story::label("Effect","效果"),modes);
    p.scalar("duration",story::label("Duration","持續時間"),.4,.001,86400);
    p.scalar("amount",story::label("Amount","強度"),1,0,1);
    if (p.draft.at("kind")=="wipe" && !rules.empty()) {
        if (p.draft.value("rule","").empty()) p.draft["rule"]=rules.front();
        p.combo("rule",story::label("Rule map","遮罩"),rules);
        p.scalar("softness",story::label("Softness","柔和度"),.06,.001,.5);
    } else p.draft.erase("rule");
}

void sound(const Properties& p,const std::vector<std::string>& choices) {
    p.combo("entity",story::label("Audio source","音訊來源"),choices);
    p.combo("channel",story::label("Mix channel","混音通道"),{"voice","se","bgm"},"se");
    bool timed=p.draft.contains("duration");
    if (ImGui::Checkbox(story::label("Limit duration","限制持續時間"),&timed)) {
        if (timed) p.draft["duration"]=1.;
        else p.draft.erase("duration");
    }
    p.observe("limited");
    if (timed) p.scalar("duration",story::label("Duration (s)","持續時間（秒）"),1,.001,86400);
    p.scalar("volume",story::label("Volume","音量"),1,0,1);
    p.scalar("fadeSeconds",story::label("Fade (s)","淡化（秒）"),0,0,10);
}

} // namespace

void addLayeredLanes(Frame& frame,const Json& doc) {
    auto& lanes=frame.lanes;
    const auto& sequence=frame.sequence;
    const auto& actor=frame.state.actor;
    const auto& audio=frame.state.audio;
    const auto& sounds=frame.sounds;
    const auto& line=frame.line;
    // Sample authored data. An incoming crossfade must not feed the outgoing
    // offset back into new keys. This query dispatches no game commands.
    const auto sample=[&sequence,&line](double time) {
        return sequence.graph()->sample(line.at("id"),time);
    };
    lanes.push_back({"camera",story::label("Camera","攝影機"),IM_COL32(103,172,255,255),TrackStyle::Value,
        [sample](double t) {
            Json result{{"time",t},{"offset",{0,0}},{"ease","smooth"}};
            for (const auto& row : sample(t)) if (row[0]=="camera") result["offset"]={row[1],row[2]};
            return result;
        },xy,[](Json& key,const ObserveField& observe) {
            const Properties p{key,observe};
            p.offset();
            p.combo("ease",story::label("Ease in","緩入"),{"linear","smooth","hold"});
            return true;
        }});
    lanes.push_back({"pose",story::label("Pose","姿勢"),IM_COL32(178,149,255,255),TrackStyle::Actor,
        [sample,&actor,&doc](double t) {
            const auto& layer=doc.at("cast").at(actor).at("layers").at(0);
            for (const auto& row : sample(t)) if (row[0]=="pose" && row[1]==layer)
                return Json{{"time",t},{"actor",actor},{"offset",{row[2],row[3]}},
                    {"opacity",row[4]},{"scale",row[5]},{"ease","smooth"}};
            throw std::invalid_argument("Missing sampled actor pose");
        },xy,[](Json& key,const ObserveField& observe) {
            const Properties p{key,observe};
            p.offset();
            p.scalar("scale",story::label("Scale","縮放"),1,.01,100);
            p.scalar("opacity",story::label("Opacity","不透明度"),1,0,1);
            p.combo("ease",story::label("Ease in","緩入"),{"linear","smooth","hold"});
            return true;
        }});
    lanes.push_back({"expression",story::label("Expression","表情"),IM_COL32(246,143,199,255),TrackStyle::Actor,
        [&actor,&line,&sequence](double t) {
            Json result{{"time",t},{"actor",actor}};
            for (const auto& place : line.at("actors"))
                if (place.at("actor")==actor) result["expression"]=place.at("expression");
            for (const auto& held : laneKeys(line,"expression",actor,sequence.graph()->projection().tracks()))
                if (held.at("time")<=t) result["expression"]=held.at("expression");
            return result;
        },[](const Json& key){return key.at("expression").get<std::string>();},
        [&doc](Json& key,const ObserveField& observe) {
            std::vector<std::string> names;
            const auto& cast=doc.at("cast").at(key.at("actor").get<std::string>());
            for (const auto& item : cast.at("expressions").items()) names.push_back(item.key());
            Properties{key,observe}.combo("expression",story::label("Expression","表情"),names);
            return true;
        }});
    lanes.push_back({"transition",story::label("Transition","轉場"),IM_COL32(255,175,86,255),TrackStyle::Transition,
        [](double t) { return Json{{"time",t},{"kind","dissolve"},{"duration",.4},{"amount",1.},{"softness",.06}}; },
        [](const Json& key){return key.at("kind").get<std::string>();},
        [&sequence](Json& key,const ObserveField& observe) {
            transition({key,observe},sequence.scene()->rules);
            return true;
        }});
    lanes.push_back({"audio",story::label("Audio","音訊"),IM_COL32(242,204,108,255),TrackStyle::Audio,
        [&audio](double t) { return Json{{"time",t},{"entity",audio},{"volume",.8},{"fadeSeconds",.02}}; },
        [](const Json& key){return key.value("channel","se")+" / "+key.at("entity").get<std::string>();},
        [&sounds](Json& key,const ObserveField& observe) {
            sound({key,observe},sounds);
            return true;
        }});
}
} // namespace azurerender::story::timeline
