#include "plugins/narrative/authoring/StoryTimeline.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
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
void fields(const Json& key, std::initializer_list<std::string_view> allowed) {
    require(key.is_object(), "Expected a timeline key object");
    for (const auto& pair : key.items())
        require(std::find(allowed.begin(), allowed.end(), pair.key()) != allowed.end(), "Unexpected timeline field");
}
bool castLane(const std::string& lane) { return lane == "pose" || lane == "expression"; }
bool legacyCamera(const Json& track) { return track.at("from").at(0) == "camera"; }
bool byTime(const Json& a, const Json& b) { return a.at("time").get<double>() < b.at("time").get<double>(); }

// A contiguous legacy camera tween is equivalent to two absolute keys with the
// interpolation curve stored on the destination. Only migrate on camera edits.
Json readCamera(const Json& node) {
    auto result = Json::array();
    if (!node.contains("tracks")) return result;
    for (const auto& span : node.at("tracks")) {
        if (!legacyCamera(span)) continue;
        const auto event = [](const Json& time, const Json& row, const std::string& ease) {
            return Json{{"time", time}, {"offset", {row.at(1), row.at(2)}}, {"ease", ease}};
        };
        const auto first = event(span.at("start"), span.at("from"), "linear");
        if (result.empty() || result.back().at("time") < first.at("time")) {
            auto begin = first;
            begin["ease"] = "hold";
            result.push_back(begin);
        } else {
            require(result.back().at("time") == first.at("time") && result.back().at("offset") == first.at("offset"),
                    "Overlapping or discontinuous camera segments must be separated before editing");
        }
        result.push_back(event(span.at("end"), span.at("to"), span.value("ease", "linear")));
    }
    return result;
}

// Discrete tracks hold the last key. The following key supplies the curve
// used to approach it. Before the first key the legacy sample stays intact.
struct Span {
    const Json* a{};
    const Json* b{};
    double f{};
    Span(const Json& keys, const std::string& actor, double time) {
        for (const auto& key : keys) {
            if (key.value("actor", "") != actor) continue;
            if (key.at("time").get<double>() <= time) a = &key;
            else { b = &key; break; }
        }
        if (!a) return;
        if (!b || b->value("ease", "linear") == "hold") { b = a; return; }
        const double start = a->at("time");
        f = (time - start) / (b->at("time").get<double>() - start);
        if (b->value("ease", "linear") == "smooth") f = f * f * (3. - 2. * f);
    }
    double number(const char* name, int index = -1) const {
        const auto get = [&](const Json& key) {
            const auto& field = key.at(name);
            return (index == -1 ? field : field.at(index)).get<double>();
        };
        const double initial = get(*a);
        return initial + f * (get(*b) - initial);
    }
};
} // namespace

void validateTimeline(const Json& story, const Json& node) {
    if (!node.contains("timeline")) return;
    const auto& data = node.at("timeline");
    fields(data, {"camera", "pose", "expression"});
    std::set<std::string> actors;
    if (node.contains("actors")) for (const auto& p : node.at("actors")) actors.insert(p.at("actor").get<std::string>());
    std::size_t budget = 320;
    for (const auto& [lane, keys] : data.items()) {
        require(keys.is_array() && keys.size() <= budget, "Too many timeline keys");
        budget -= keys.size();
        double time = -1.;
        std::set<std::string> used;
        for (const auto& key : keys) {
            if (lane == "camera") fields(key, {"time", "offset", "ease"});
            else if (lane == "pose") fields(key, {"time", "actor", "offset", "opacity", "scale", "ease"});
            else fields(key, {"time", "actor", "expression"});
            check(key.at("time"), 0, 86400);
            const double at = key.at("time");
            require(at >= time, "Timeline keys must be ordered");
            if (at > time) used.clear();
            time = at;
            const auto actor = key.value("actor", "");
            require(used.insert(actor).second, "Repeated timeline key");
            if (castLane(lane)) require(actors.count(actor) != 0, "Unknown timeline actor");
            if (lane == "expression") {
                require(story.at("cast").at(actor).at("expressions").contains(key.at("expression").get<std::string>()),
                        "Unknown timeline expression");
                continue;
            }
            const auto& xy = key.at("offset");
            require(xy.is_array() && xy.size() == 2, "Expected an XY offset");
            for (const auto& v : xy) check(v, -100000, 100000);
            const auto ease = key.value("ease", "linear");
            require(ease == "linear" || ease == "smooth" || ease == "hold", "Invalid timeline interpolation");
            if (lane == "pose") {
                check(key.at("opacity"), 0, 1);
                check(key.at("scale"), .01, 100);
            }
        }
    }
    if (data.contains("camera") && !data.at("camera").empty() && node.contains("tracks"))
        for (const auto& t : node.at("tracks")) require(!legacyCamera(t), "Ambiguous camera animation");
}

void sampleTimeline(const Json& story, const Json& node, double seconds, Json& rows) {
    if (!node.contains("timeline")) return;
    const auto& data = node.at("timeline");
    std::map<std::string, std::size_t> poses;
    std::size_t camera = 0;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        if (rows[i][0] == "pose") poses.emplace(rows[i][1].get<std::string>(), i);
        else if (rows[i][0] == "camera") camera = i;
    }
    if (data.contains("camera")) {
        const Span span(data.at("camera"), {}, seconds);
        if (span.a) {
            Json value = Json::array({"camera", span.number("offset", 0), span.number("offset", 1)});
            if (camera) rows[camera] = std::move(value);
            else rows.push_back(std::move(value));
        }
    }
    if (!node.contains("actors")) return;
    const auto empty = Json::array();
    for (const auto& place : node.at("actors")) {
        const auto actor = place.at("actor").get<std::string>();
        const auto& cast = story.at("cast").at(actor);
        const Span pose(data.contains("pose") ? data.at("pose") : empty, actor, seconds);
        const Span face(data.contains("expression") ? data.at("expression") : empty, actor, seconds);
        for (const auto& id : cast.at("layers")) {
            const auto item = id.get<std::string>();
            auto& row = rows.at(poses.at(item));
            if (pose.a) {
                row[2] = pose.number("offset", 0);
                row[3] = pose.number("offset", 1);
                row[4] = pose.number("opacity");
                row[5] = pose.number("scale");
            }
            if (face.a) {
                const auto name = face.a->at("expression").get<std::string>();
                row[6] = cast.at("expressions").at(name).value(item, 0u);
            }
        }
    }
}

double lastTimelineKey(const Json& node) {
    double end = 0.;
    if (node.contains("cues") && !node.at("cues").empty())
        end = node.at("cues").back().at("time").get<double>();
    if (node.contains("audio"))
        for (const auto& cue : node.at("audio")) end = std::max(end, cue.value("start", 0.));
    if (node.contains("timeline"))
        for (const auto& lane : node.at("timeline"))
            if (!lane.empty()) end = std::max(end, lane.back().at("time").get<double>());
    return end;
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

Json laneKeys(const Json& node, const std::string& lane, const std::string& actor) {
    auto keys = Json::array();
    if (cueLane(lane)) {
        const auto type = cueType(lane);
        if (node.contains("cues")) for (const auto& key : node.at("cues"))
            if (key.at("type") == type) keys.push_back(key);
        return keys;
    }
    if (lane == "transition") {
        if (node.contains("transitionEffect")) {
            auto fx = node.at("transitionEffect");
            fx["time"] = fx.value("start", 0.);
            fx["duration"] = fx.value("duration", node.value("transition", 0.));
            fx.erase("start");
            keys.push_back(std::move(fx));
        }
        return keys;
    }
    if (lane == "audio") {
        if (node.contains("audio")) {
            for (auto cue : node.at("audio")) {
                cue["time"] = cue.value("start", 0.);
                cue.erase("start");
                keys.push_back(std::move(cue));
            }
        }
        return keys;
    }
    require(lane == "camera" || castLane(lane), "Unknown story lane");
    if (node.contains("timeline") && node.at("timeline").contains(lane)) {
        for (const auto& key : node.at("timeline").at(lane))
            if (!castLane(lane) || key.at("actor") == actor) keys.push_back(key);
    }
    if (lane == "camera" && keys.empty()) return readCamera(node);
    return keys;
}

void editTimeline(Json& node, const Json& request) {
    const auto lane = request.at("lane").get<std::string>();
    const auto actor = request.value("actor", "");
    const auto action = request.at("action").get<std::string>();
    require(castLane(lane) == !actor.empty(), "Actor required only for pose and expression lanes");
    const bool cue = cueLane(lane);
    auto keys = cue ? node.value("cues",Json::array()) : laneKeys(node,lane,actor);
    if (cue && request.contains("key"))
        require(request.at("key").at("type")==cueType(lane),"Command type does not match the selected lane");
    if (action == "add") {
        require(request.at("key").is_object(), "Missing key");
        keys.push_back(request.at("key"));
        if (castLane(lane)) keys.back()["actor"] = actor;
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
        else if (action == "set") {
            require(request.at("key").is_object(), "Missing key");
            keys.at(index) = request.at("key");
            if (castLane(lane)) keys.at(index)["actor"] = actor;
        } else throw std::invalid_argument("Unknown timeline operation");
    }
    for (const auto& key : keys) check(key.at("time"), 0, 86400);
    std::stable_sort(keys.begin(), keys.end(), byTime);
    if (cue) {
        if (keys.empty()) node.erase("cues");
        else node["cues"] = std::move(keys);
        return;
    }
    if (lane == "transition" || lane == "audio") {
        for (auto& key : keys) {
            key["start"] = key.at("time");
            key.erase("time");
        }
        if (lane == "transition") {
            require(keys.size() <= 1, "One incoming transition per node");
            if (keys.empty()) node.erase("transitionEffect");
            else node["transitionEffect"] = keys.front();
        } else if (keys.empty()) node.erase("audio");
        else node["audio"] = std::move(keys);
        return;
    }
    if (lane == "camera" && node.contains("tracks")) {
        auto& spans = node.at("tracks");
        spans.erase(std::remove_if(spans.begin(), spans.end(), legacyCamera), spans.end());
        if (spans.empty()) node.erase("tracks");
    }
    auto& timeline = node["timeline"];
    if (timeline.is_null()) timeline = Json::object();
    if (castLane(lane) && timeline.contains(lane)) {
        for (const auto& other : timeline.at(lane)) if (other.at("actor") != actor) keys.push_back(other);
        std::stable_sort(keys.begin(), keys.end(), byTime);
    }
    if (keys.empty()) timeline.erase(lane);
    else timeline[lane] = std::move(keys);
    if (timeline.empty()) node.erase("timeline");
}
} // namespace azurerender::story
