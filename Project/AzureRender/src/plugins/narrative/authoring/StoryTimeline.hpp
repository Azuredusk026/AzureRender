#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

namespace azurerender::story {
// A lane is one camera, one cast member, a project command, the scene
// transition or the audio cues. The timeline uses seconds in the node's clock.
inline constexpr std::string_view cuePrefix = "cue:";
inline bool cueLane(std::string_view name) { return name.substr(0,cuePrefix.size()) == cuePrefix; }
inline std::string cueType(const std::string& lane) { return lane.substr(cuePrefix.size()); }
void validateTimeline(const nlohmann::json& story, const nlohmann::json& node);
void sampleTimeline(const nlohmann::json& story, const nlohmann::json& node,
                    double seconds, nlohmann::json& rows);
double lastTimelineKey(const nlohmann::json& node);
nlohmann::json activeCues(const nlohmann::json& node, double seconds);
nlohmann::json laneKeys(const nlohmann::json& node, const std::string& lane, const std::string& actor);
void editTimeline(nlohmann::json& node, const nlohmann::json& request);
} // namespace azurerender::story
