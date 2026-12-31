#include "StoryAuthoring.hpp"
#include "StoryChoices.hpp"
#include "StoryCommandEdits.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

// A line field operates on the current edit candidate. Command parameters
// belong to the project's command schema and never pass through this table.
struct LineEdit {
    Json& document;
    Json& node;
    const Json& args;
    const Json& value;

    Json& choice() const {
        return node.at("choices").at(args.at("choice").get<std::size_t>());
    }
    Json& actor(const std::string& id) const {
        auto& actors=node.at("actors");
        for (auto& item : actors) if (item.at("actor")==id) return item;
        throw std::invalid_argument("Unknown actor placement");
    }
    void target(const char* set,const char* clear) const {
        if (value.get_ref<const std::string&>().empty()) throw std::invalid_argument("Empty choice target");
        auto& row=choice();
        row[set]=value;
        row.erase(clear);
        row.erase("input");
        checkNewRoute(document,node.at("id"),row);
    }
};

void pose(const LineEdit& edit) {
    auto& placed=edit.actor(edit.args.at("actor").get_ref<const std::string&>());
    for (const auto* key : {"offset","scale","opacity"})
        if (edit.value.contains(key)) placed[key]=edit.value.at(key);
}

void expression(const LineEdit& edit) {
    const auto& actors=edit.node.at("actors");
    if (!actors.is_array() || actors.empty()) throw std::invalid_argument("Missing actor placement");
    const auto id=edit.args.value("actor",actors.front().at("actor").get<std::string>());
    edit.actor(id)["expression"]=edit.value;
}

void upsertCue(const LineEdit& edit) {
    auto& node=edit.node;
    const auto& value=edit.value;
    if (!value.value("entity", Json()).is_string() || value.value("entity", "").empty())
        throw std::invalid_argument("Audio cue requires an entity");
    const auto volume = value.value("volume", 1.0);
    const auto fade = value.value("fadeSeconds", 0.0);
    if (!std::isfinite(volume) || volume < 0 || volume > 1 || !std::isfinite(fade) || fade < 0 || fade > 10)
        throw std::invalid_argument("Audio cue values are outside their ranges");
    if (!node.contains("audio")) node["audio"] = Json::array();
    auto& cues = node["audio"];
    const auto found = std::find_if(cues.begin(), cues.end(), [&](const auto& item) { return item.value("entity", "") == value.at("entity"); });
    Json cue = {{"entity", value.at("entity")}, {"volume", volume}, {"fadeSeconds", fade}};
    if (found == cues.end()) cues.insert(cues.begin(), std::move(cue));
    else {
        if (found->contains("start")) cue["start"] = found->at("start");
        *found = std::move(cue);
    }
}

void removeCue(const LineEdit& edit) {
    auto& node=edit.node;
    const auto& value=edit.value;
    if (!node.contains("audio") || !node["audio"].is_array()) return;
    const auto entity = value.get<std::string>();
    auto& cues = node["audio"];
    cues.erase(std::remove_if(cues.begin(), cues.end(), [&](const auto& item) { return item.value("entity", "") == entity; }), cues.end());
}

void seconds(const LineEdit& edit) {
    const auto count=edit.value.get<double>();
    if (!std::isfinite(count) || count<0 || count>86400)
        throw std::invalid_argument("Expected a time from 0 to 86400 seconds");
    edit.node[edit.args.at("field").get_ref<const std::string&>()]=edit.value;
}

struct Field {
    bool (Json::*accept)() const;
    void (*apply)(const LineEdit&);
};

const auto& lineFields() {
    static const std::map<std::string,Field> fields{
        {"duration",    {&Json::is_number,seconds}},
        {"transition",  {&Json::is_number,seconds}},
        {"ending",      {&Json::is_boolean,[](const LineEdit& e) {
            if (e.value.get<bool>()) e.node["ending"]=true;
            else e.node.erase("ending");
        }}},
        {"text",        {&Json::is_string,[](const LineEdit& e) { e.node["text"]=e.value; }}},
        {"speaker",     {&Json::is_string,[](const LineEdit& e) { e.node["speaker"]=e.value; e.node.erase("speakerActor"); }}},
        {"speakerActor",{&Json::is_string,[](const LineEdit& e) { e.node["speakerActor"]=e.value; e.node.erase("speaker"); }}},
        {"preset",      {&Json::is_string,[](const LineEdit& e) { e.node["preset"]=e.value; }}},
        {"theme",       {&Json::is_string,[](const LineEdit& e) { e.node["theme"]=e.value; }}},
        {"next",        {&Json::is_string,[](const LineEdit& e) {
            e.node.erase("input");
            if (e.value=="") e.node.erase("next");
            else {
                e.node["next"]=e.value;
                checkNewRoute(e.document,e.node.at("id"),e.node);
            }
        }}},
        {"choiceText",  {&Json::is_string,[](const LineEdit& e) { e.choice()["text"]=e.value; }}},
        {"choiceNext",  {&Json::is_string,[](const LineEdit& e) { e.target("next","link"); }}},
        {"choiceLink",  {&Json::is_string,[](const LineEdit& e) { e.target("link","next"); }}},
        {"choiceWhen",  {&Json::is_object,[](const LineEdit& e) { e.choice()["when"]=e.value; }}},
        {"choiceSet",   {&Json::is_object,[](const LineEdit& e) { e.choice()["set"]=e.value; }}},
        {"choiceAdd",   {&Json::is_object,[](const LineEdit& e) {
            const auto count=e.node.contains("choices") ? e.node.at("choices").size() : 0;
            editChoice(e.document,e.node,{{"action","add"},{"index",count},{"value",e.value}});
        }}},
        {"choiceRemove",{nullptr,[](const LineEdit& e) {
            editChoice(e.document,e.node,{{"action","remove"},{"index",e.args.at("choice")},{"expected",e.choice()}});
        }}},
        {"pose",        {&Json::is_object,pose}},
        {"expression",  {&Json::is_string,expression}},
        {"audioCue",    {&Json::is_object,upsertCue}},
        {"audioRemove", {&Json::is_string,removeCue}}
    };
    return fields;
}
} // namespace

Json lineFieldSchema() {
    auto names=Json::array();
    for (const auto& entry : lineFields()) names.push_back(entry.first);
    return {{"type","string"},{"maxLength",32},{"enum",std::move(names)}};
}

void patchLine(Json& document, const Json& args) {
    auto& node=nodeById(document,args.at("node").get_ref<const std::string&>());
    if (node.contains("command")) throw std::invalid_argument("Edit command parameters through the command schema");
    const auto& name=args.at("field").get_ref<const std::string&>();
    const auto& fields=lineFields();
    const auto it=fields.find(name);
    if (it==fields.end()) throw std::invalid_argument("Unknown Story writing field: "+name);
    const auto& value=args.at("value");
    const auto& field=it->second;
    if (field.accept && !(value.*field.accept)()) throw std::invalid_argument("Invalid value for "+name);
    field.apply({document,node,args,value});
}
} // namespace azurerender::story
