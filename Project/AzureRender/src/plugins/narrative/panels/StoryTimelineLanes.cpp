#include "StoryTimelineLanes.hpp"
#include "assets/Layered2DState.hpp"
#include "plugins/narrative/authoring/StoryTimeline.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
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
    p.combo("kind","Effect",modes);
    p.scalar("duration","Duration",.4,.001,86400);
    p.scalar("amount","Amount",1,0,1);
    if (p.draft.at("kind")=="wipe" && !rules.empty()) {
        if (p.draft.value("rule","").empty()) p.draft["rule"]=rules.front();
        p.combo("rule","Rule map",rules);
        p.scalar("softness","Softness",.06,.001,.5);
    } else p.draft.erase("rule");
}

void sound(const Properties& p,const std::vector<std::string>& choices) {
    p.combo("entity","Audio source",choices);
    p.combo("channel","Mix channel",{"voice","se","bgm"},"se");
    bool timed=p.draft.contains("duration");
    if (ImGui::Checkbox("Limit duration",&timed)) {
        if (timed) p.draft["duration"]=1.;
        else p.draft.erase("duration");
    }
    p.observe("limited");
    if (timed) p.scalar("duration","Duration (s)",1,.001,86400);
    p.scalar("volume","Volume",1,0,1);
    p.scalar("fadeSeconds","Fade (s)",0,0,10);
}

std::string cueId(const Json& node) {
    const auto used=[&](const std::string& id) {
        return node.contains("cues") && std::any_of(node.at("cues").begin(),node.at("cues").end(),
            [&](const auto& key){return key.at("id")==id;});
    };
    std::size_t n=1;
    while (used("key-"+std::to_string(n))) ++n;
    return "key-"+std::to_string(n);
}

void addProjectLanes(std::vector<TimelineLane>& lanes,const Json& line,
                     const narrative::NarrativeCommandRegistry& catalog) {
    for (const auto& entry : catalog.entries()) {
        const auto& schema=entry.second;
        if (!schema.timeline) continue;
        lanes.push_back({std::string(cuePrefix)+schema.id,schema.title,
            ImGui::ColorConvertFloat4ToU32(commandTint(schema.rgb)),TrackStyle::Event,
            [&schema,&line](double time) {
                return Json{{"id",cueId(line)},{"type",schema.id},{"time",time},{"params",schema.parameters.defaults()}};
            },
            [](const Json& key){return key.at("id").get<std::string>();},
            [&schema](Json& key,const ObserveField& observe) {
                return commandFields(schema.parameters,key.at("params"),observe);
            }});
    }
}
} // namespace

std::vector<TimelineLane> timelineLanes(const Json& doc,const Json& line,
        const StorySequencePreview& sequence,const std::string& actor,
        const std::string& audio,const std::vector<std::string>& sounds) {
    std::vector<TimelineLane> lanes;
    if (!sequence.graph()->projection().tracks()) {
        addProjectLanes(lanes,line,*sequence.graph()->catalog());
        return lanes;
    }
    // Sample authored data. An incoming crossfade must not feed the outgoing
    // offset back into new keys. This query dispatches no game commands.
    const auto sample=[&sequence,&line](double time) {
        return sequence.graph()->sample(line.at("id"),time);
    };
    lanes.push_back({"camera","Camera",IM_COL32(103,172,255,255),TrackStyle::Value,
        [sample](double t) {
            Json result{{"time",t},{"offset",{0,0}},{"ease","smooth"}};
            for (const auto& row : sample(t)) if (row[0]=="camera") result["offset"]={row[1],row[2]};
            return result;
        },xy,[](Json& key,const ObserveField& observe) {
            const Properties p{key,observe};
            p.offset();
            p.combo("ease","Ease in",{"linear","smooth","hold"});
            return true;
        }});
    lanes.push_back({"pose","Pose",IM_COL32(178,149,255,255),TrackStyle::Actor,
        [sample,&actor,&doc](double t) {
            const auto& layer=doc.at("cast").at(actor).at("layers").at(0);
            for (const auto& row : sample(t)) if (row[0]=="pose" && row[1]==layer)
                return Json{{"time",t},{"actor",actor},{"offset",{row[2],row[3]}},
                    {"opacity",row[4]},{"scale",row[5]},{"ease","smooth"}};
            throw std::invalid_argument("Missing sampled actor pose");
        },xy,[](Json& key,const ObserveField& observe) {
            const Properties p{key,observe};
            p.offset();
            p.scalar("scale","Scale",1,.01,100);
            p.scalar("opacity","Opacity",1,0,1);
            p.combo("ease","Ease in",{"linear","smooth","hold"});
            return true;
        }});
    lanes.push_back({"expression","Expression",IM_COL32(246,143,199,255),TrackStyle::Actor,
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
            Properties{key,observe}.combo("expression","Expression",names);
            return true;
        }});
    lanes.push_back({"transition","Transition",IM_COL32(255,175,86,255),TrackStyle::Transition,
        [](double t) { return Json{{"time",t},{"kind","dissolve"},{"duration",.4},{"amount",1.},{"softness",.06}}; },
        [](const Json& key){return key.at("kind").get<std::string>();},
        [&sequence](Json& key,const ObserveField& observe) {
            transition({key,observe},sequence.scene()->rules);
            return true;
        }});
    lanes.push_back({"audio","Audio",IM_COL32(242,204,108,255),TrackStyle::Audio,
        [&audio](double t) { return Json{{"time",t},{"entity",audio},{"volume",.8},{"fadeSeconds",.02}}; },
        [](const Json& key){return key.value("channel","se")+" / "+key.at("entity").get<std::string>();},
        [&sounds](Json& key,const ObserveField& observe) {
            sound({key,observe},sounds);
            return true;
        }});
    addProjectLanes(lanes,line,*sequence.graph()->catalog());
    return lanes;
}
} // namespace azurerender::story
