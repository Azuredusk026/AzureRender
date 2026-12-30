#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>

namespace azurerender::story {
// Project-defined cues always use the global ordered stream. A stage may
// additionally expose a codec for domain-specific tracks in older documents.
struct TimelineCodec {
    using Json = nlohmann::json;
    // An empty field denotes a global lane. A scoped lane records the
    // selected identity under the field owned by its stage.
    std::string (*scopeField)(const std::string&);
    Json (*read)(const Json&,const std::string&,const std::string&);
    void (*write)(Json&,const std::string&,const std::string&,Json);
};
inline constexpr std::string_view cuePrefix = "cue:";
inline bool cueLane(std::string_view name) { return name.substr(0,cuePrefix.size()) == cuePrefix; }
inline std::string cueType(const std::string& lane) { return lane.substr(cuePrefix.size()); }
double lastTimelineKey(const nlohmann::json& node);
nlohmann::json activeCues(const nlohmann::json& node, double seconds);
nlohmann::json laneKeys(const nlohmann::json& node, const std::string& lane, const std::string& scope,
                        const TimelineCodec* tracks = nullptr);
void editTimeline(nlohmann::json& node, const nlohmann::json& request,
                  const TimelineCodec* tracks = nullptr);
} // namespace azurerender::story
