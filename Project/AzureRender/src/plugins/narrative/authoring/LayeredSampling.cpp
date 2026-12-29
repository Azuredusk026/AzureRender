#include "plugins/narrative/authoring/StoryDocument.hpp"
#include "plugins/narrative/authoring/LayeredTimeline.hpp"
#include "plugins/narrative/authoring/StoryLayout.hpp"

#include "LayeredStory.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

bool indexed(std::string_view command) {
    return command == "pose" || command == "light" || command == "motion" ||
           command == "deform" || command == "particle" || command == "lightColor";
}

std::string identity(const Json& row) {
    const auto& command = row.at(0).get_ref<const std::string&>();
    return indexed(command) ? command + ":" + row.at(1).dump() : command;
}

// Lua and the inspector both start from a complete pose. The optional scene
// validates inactive keys too, so an invalid future pose cannot break a drag.
class Sample {
public:
    Json rows = Json::array({Json::array({"reset"})});
    Sample(const Json& story, const Json& node, const std::vector<std::string>& layers,
           double seconds, double textEnd, const Layered2DScene* scene) : seconds_(seconds), scene_(scene) {
        if (node.contains("command")) return; // Control nodes are side-effect free on a seek.
        const auto& preset = story.at("presets").at(node.at("preset").get<std::string>());
        for (const auto& row : preset) if (row.at(0) != "reset") add(row);
        const bool speaking = seconds + 1e-9 < textEnd;
        // A silent seek has no PCM level. Only legacy unvoiced cycles use time.
        const bool voice = node.contains("audio") && std::any_of(node.at("audio").begin(), node.at("audio").end(),
            [](const Json& cue) { return cue.value("channel", "") == "voice"; });
        std::map<std::string, Json> poses;
        if (node.contains("actors")) {
            const auto& placements = node.at("actors");
            if (!placements.is_array() || placements.size() > 128)
                throw std::invalid_argument("Expected cast placements");
            for (const auto& place : placements) {
                if (!place.is_object()) throw std::invalid_argument("Invalid cast placement");
                for (const auto& f : place.items())
                    if (f.key() != "actor" && f.key() != "expression" && f.key() != "offset" &&
                        f.key() != "scale" && f.key() != "opacity")
                        throw std::invalid_argument("Unexpected placement field: " + f.key());
                const auto& actor = story.at("cast").at(place.at("actor").get<std::string>());
                const auto& expression = actor.at("expressions").at(place.at("expression").get<std::string>());
                const auto at = place.value("offset", Json::array({0, 0}));
                if (!at.is_array() || at.size() != 2) throw std::invalid_argument("Invalid actor offset");
                for (const auto& item : actor.at("layers")) {
                    const auto id = item.get<std::string>();
                    if (poses.count(id)) throw std::invalid_argument("Repeated actor placement");
                    const auto variant = expression.value(id, 0u);
                    poses.emplace(id, Json::array({"pose", id, at.at(0), at.at(1), place.value("opacity", 1.),
                                                  place.value("scale", 1.), variant}));
                }
            }
        }
        for (const auto& id : layers) {
            const auto it = poses.find(id);
            if (it == poses.end()) add(Json::array({"pose", id, 0, 0, 0, 1, 0}));
            else add(it->second);
        }
        if (node.contains("tracks")) {
            const auto& tracks = node.at("tracks");
            if (!tracks.is_array() || tracks.size() > 320) throw std::invalid_argument("Invalid track array");
            for (const auto& t : tracks) tween(t);
        }
        if (node.contains("actors")) {
            for (const auto& place : node.at("actors")) {
                const auto& actor = story.at("cast").at(place.at("actor").get<std::string>());
                if (speaking && !voice && node.contains("speakerActor") && node.at("speakerActor") == place.at("actor"))
                    face(actor, "mouth");
                face(actor, "blink");
            }
        }
        if (node.contains("mouth")) cycle(node.at("mouth"), false, speaking && !voice);
        if (node.contains("blink")) cycle(node.at("blink"), true, true);
        sampleTimeline(story, node, seconds, rows);
        if (story.value("storyVersion", 1) == 2) {
            if (!layers.empty() && story.at("skin").contains("layout")) {
                const StoryLayout layout(story);
                const auto& box=layout.boxes[StoryLayout::Actors];
                if (box!=layout.reference) rows.push_back(Json::array({"frame",layers,layout.reference,box}));
            }
            rows.push_back(Json::array({"time", seconds}));
        }
    }

private:
    double seconds_;
    const Layered2DScene* scene_;
    std::map<std::string, std::size_t> indices_;

    void add(const Json& row) {
        if (!indices_.emplace(identity(row), rows.size()).second)
            throw std::invalid_argument("Duplicate target in preset or actor group: " + identity(row));
        rows.push_back(row);
    }

    void check(const Json& row) const {
        if (!scene_) return;
        Layered2DState scratch;
        applyLayered2DCommands(*scene_, scratch, Json::array({row}));
    }

    void tween(const Json& t) {
        const double start = t.at("start"), end = t.at("end");
        const auto ease = t.value("ease", "linear");
        const auto& a = t.at("from");
        const auto& b = t.at("to");
        check(a);
        check(b);
        const auto id = identity(b);
        if (t.size() != 4 + t.count("ease") || !(start >= 0 && end > start && end <= 86400) ||
            (ease != "smooth" && ease != "linear") || identity(a) != id || !indices_.count(id))
            throw std::invalid_argument("Invalid story track: " + id);
        if (seconds_ < start) return;
        auto& target = rows.at(indices_.at(id));
        if (seconds_ >= end) { target = b; return; }
        target = a;
        if (b.at(0) == "lensWeatherFirst") return;
        double f = (seconds_ - start) / (end - start);
        if (ease == "smooth") f = f*f*(3.0 - 2.0*f);
        const std::size_t offset = indexed(b.at(0).get_ref<const std::string&>()) ? 2 : 1;
        for (std::size_t i = offset; i < b.size(); ++i) {
            if (b.at(0) == "pose" && i == 6) continue;
            const double initial = a.at(i);
            target.at(i) = initial + f*(b.at(i).get<double>() - initial);
        }
    }

    bool active(const Json& action, bool blink) const {
        const double period = action.at("period");
        const double width = blink ? action.at("closedFor").get<double>() : period * .5;
        if (!(period >= .001 && period <= 86400 && width >= 0 && width <= period))
            throw std::invalid_argument("Invalid variant cycle");
        return std::fmod(seconds_, period) >= period - width;
    }

    Json& pose(const std::string& item) {
        return rows.at(indices_.at("pose:" + Json(item).dump()));
    }

    void face(const Json& actor, const char* name) {
        if (!actor.contains(name)) return;
        const auto& action = actor.at(name);
        if (!action.contains("period")) return;
        if (!active(action, std::string_view(name) == "blink")) return;
        const auto& expression = actor.at("expressions").at(action.at("expression").get<std::string>());
        for (const auto& [item, variant] : expression.items()) pose(item).at(6) = variant;
    }

    void cycle(const Json& action, bool blink, bool enabled) {
        auto& row = pose(action.at("item"));
        if (scene_) {
            auto test = row;
            test.at(6) = action.at("variant");
            check(test);
        }
        if (active(action, blink) && enabled) row.at(6) = action.at("variant");
    }
};
} // namespace

void LayeredProjection::validateNode(const Json& story,const Layered2DScene& scene, const Json& line,double end) const {
    const Sample candidate(story, line, castLayers_, 0., end, &scene);
    Layered2DState state;
    applyLayered2DCommands(scene, state, candidate.rows);
    // A delayed camera track can add a row after the initial sample.
    if (candidate.rows.size() == 320 && line.contains("timeline")) {
        const auto& timeline = line.at("timeline");
        if (timeline.contains("camera") && !timeline.at("camera").empty() &&
            std::none_of(candidate.rows.begin(), candidate.rows.end(), [](const auto& row) { return row[0] == "camera"; }))
            throw std::invalid_argument("No room for timeline camera in visual preset");
    }
}

Json LayeredProjection::sample(const StoryDocument& document,const std::string& id, double seconds) const {
    if (!(seconds >= 0 && seconds <= 86400)) throw std::invalid_argument("Invalid sequence time");
    return Sample(document.value(), document.node(id), castLayers_, seconds, document.textEnd(id), nullptr).rows;
}

Json LayeredProjection::blend(const StoryDocument& document,const std::string& id, double seconds, const std::string& origin,
                               double originTime, const Json& effect) const {
    auto rows = document.sample(id, seconds);
    const auto tween = document.node(id).value("transition", 0.);
    const auto duration = effect.value("duration", tween);
    const auto start = effect.value("start", 0.);
    const bool blend = duration > 0 && seconds < start + duration && effect.value("kind", "off") != "off";
    if (!blend && seconds >= tween) return rows;
    auto previous = document.sample(origin, originTime);
    // Match the director's independent pose tween, including discrete fields.
    if (seconds < tween) {
        const auto t = seconds / tween;
        const double ratio = t*t*(3.-2.*t);
        std::map<std::string, const Json*> byName;
        for (const auto& row : previous) byName.emplace(identity(row), &row);
        for (auto& row : rows) {
            if (row[0] == "reset" || row[0] == "time" || row[0] == "frame") continue;
            const auto it = byName.find(identity(row));
            if (it == byName.end()) continue;
            const auto& a = *it->second;
            if (row[0] == "lensWeatherFirst") { row = a; continue; }
            const auto first = indexed(row[0].get_ref<const std::string&>()) ? 2u : 1u;
            for (std::size_t j = first; j < row.size(); ++j) {
                if (row[0] == "pose" && j == 6) row[j] = a[j];
                else row[j] = a[j].get<double>() + (row[j].get<double>() - a[j].get<double>()) * ratio;
            }
        }
    }
    if (blend) {
        const auto progress = std::clamp((seconds - start) / duration, 0., 1.);
        rows.push_back(Json::array({"transition", effect.at("kind"), progress, effect.value("amount", 1.),
                                   effect.value("softness", .06), effect.value("rule", ""), std::move(previous)}));
    }
    return rows;
}
} // namespace azurerender::story
