#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender::story {
// A lane is one camera, one cast member's pose or expression, the scene
// transition or the audio cues. The timeline uses seconds in the node's clock.
void validateTimeline(const nlohmann::json& story, const nlohmann::json& node);
void sampleTimeline(const nlohmann::json& story, const nlohmann::json& node,
                    double seconds, nlohmann::json& rows);
double lastTimelineKey(const nlohmann::json& node);
nlohmann::json activeCues(const nlohmann::json& node, double seconds);
nlohmann::json laneKeys(const nlohmann::json& node, const std::string& lane, const std::string& actor);
void editTimeline(nlohmann::json& node, const nlohmann::json& request);
} // namespace azurerender::story
