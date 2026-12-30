#include "StoryTimeline.hpp"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

void require(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}
void check(const Json& value, double low, double high) {
    require(value.is_number() && value.get<double>() >= low && value.get<double>() <= high, "Timeline value out of range");
}
bool byTime(const Json& a, const Json& b) { return a.at("time").get<double>() < b.at("time").get<double>(); }
} // namespace

double lastTimelineKey(const Json& node) {
    if (node.contains("cues") && !node.at("cues").empty())
        return node.at("cues").back().at("time").get<double>();
    return 0.;
}

Json activeCues(const Json& node, double seconds) {
    Json active = Json::object();
    if (node.contains("audio")) {
        for (const auto& cue : node.at("audio")) {
            const auto id = cue.at("entity").get<std::string>();
            const auto start=cue.value("start",0.);
            if (start>seconds+1.e-9) break;
            // Later keys replace this source, including after they expire.
            if (cue.contains("duration") && seconds+1.e-9>=start+cue.at("duration").get<double>())
                active.erase(id);
            else active[id]=cue;
        }
    }
    return active;
}

Json laneKeys(const Json& node, const std::string& lane, const std::string& scope,const TimelineCodec* tracks) {
    auto keys = Json::array();
    if (cueLane(lane)) {
        const auto type = cueType(lane);
        if (node.contains("cues")) for (const auto& key : node.at("cues"))
            if (key.at("type") == type) keys.push_back(key);
        return keys;
    }
    if (!tracks) throw std::invalid_argument("This stage has no requested track");
    return tracks->read(node,lane,scope);
}

void editTimeline(Json& node, const Json& request,const TimelineCodec* tracks) {
    const auto lane = request.at("lane").get<std::string>();
    const auto action = request.at("action").get<std::string>();
    const bool cue = cueLane(lane);
    if (!cue && !tracks) throw std::invalid_argument("This stage has no requested track");
    const auto field = cue ? std::string{} : tracks->scopeField(lane);
    const auto scope = request.value("scope", std::string{});
    require(field.empty() == scope.empty(), "Incorrect track scope");
    auto selectedKey = [&]() {
        auto key = request.at("key");
        require(key.is_object(), "Missing key");
        if (!field.empty()) {
            require(!key.contains(field) || key.at(field) == scope, "Key belongs to another track");
            key[field] = scope;
        }
        return key;
    };
    auto keys = cue ? node.value("cues",Json::array()) : laneKeys(node,lane,scope,tracks);
    if (cue && request.contains("key"))
        require(request.at("key").at("type")==cueType(lane),"Command type does not match the selected lane");
    if (action == "add") {
        keys.push_back(selectedKey());
    } else {
        auto index = request.at("index").get<std::size_t>();
        if (cue) {
            // UI indices are local to a lane. Mutate in the global stream,
            // preserving the authored order of coincident events across lanes.
            const auto type = cueType(lane);
            std::size_t ordinal = 0, absolute = 0;
            for (; absolute < keys.size(); ++absolute)
                if (keys[absolute].at("type") == type && ordinal++ == index) break;
            index = absolute;
            require(request.contains("expected"),"Expected the selected command key");
            if (request.contains("key"))
                require(request.at("expected").at("id") == request.at("key").at("id"),"Cue identity cannot change");
        }
        require(index < keys.size(), "Key no longer present");
        if (request.contains("expected")) require(request.at("expected") == keys.at(index), "Key changed on disk");
        if (action == "remove") keys.erase(index);
        else if (action == "move") keys.at(index)["time"] = request.at("time");
        else if (action == "set") keys.at(index) = selectedKey();
        else throw std::invalid_argument("Unknown timeline operation");
    }
    for (const auto& key : keys) check(key.at("time"), 0, 86400);
    std::stable_sort(keys.begin(), keys.end(), byTime);
    if (cue) {
        if (keys.empty()) node.erase("cues");
        else node["cues"] = std::move(keys);
        return;
    }
    tracks->write(node,lane,scope,std::move(keys));
}
} // namespace azurerender::story
