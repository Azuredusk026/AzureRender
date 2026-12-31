#pragma once

#include "StoryCommandWidgets.hpp"
#include <vector>

namespace azurerender::narrative { class NarrativeCommandRegistry; }
namespace azurerender::story {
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

void addProjectLanes(std::vector<TimelineLane>& lanes,const nlohmann::json& line,
                     const narrative::NarrativeCommandRegistry& catalog,const EditorContext& context);
} // namespace azurerender::story
