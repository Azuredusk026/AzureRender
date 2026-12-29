#pragma once

#include "StoryCommandWidgets.hpp"
#include <vector>

namespace azurerender {
class LayeredSequencePreview;
namespace story {
enum class TrackStyle { Value, Actor, Transition, Audio, Event };

// One-frame view models. A lane editor only edits the local draft. The
// registered timeline edit is the sole path to committing a key.
struct TimelineLane {
    using Json=nlohmann::json;
    std::string name, title;
    ImU32 color;
    TrackStyle style;
    std::function<Json(double)> create;
    std::function<std::string(const Json&)> label;
    std::function<bool(Json&,const ObserveField&)> edit;
};

std::vector<TimelineLane> timelineLanes(const nlohmann::json& document, const nlohmann::json& line,
    const LayeredSequencePreview& sequence, const std::string& actor,
    const std::string& audio, const std::vector<std::string>& sounds);
}
}
