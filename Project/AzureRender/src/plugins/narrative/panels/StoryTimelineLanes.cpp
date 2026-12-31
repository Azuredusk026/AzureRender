#include "StoryTimelineLanes.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
std::string cueId(const Json& node) {
    const auto used=[&](const std::string& id) {
        return node.contains("cues") && std::any_of(node.at("cues").begin(),node.at("cues").end(),
            [&](const auto& key){return key.at("id")==id;});
    };
    std::size_t n=1;
    while (used("key-"+std::to_string(n))) ++n;
    return "key-"+std::to_string(n);
}

} // namespace

void addProjectLanes(std::vector<TimelineLane>& lanes,const Json& line,
                     const narrative::NarrativeCommandRegistry& catalog,const EditorContext& context) {
    for (const auto& entry : catalog.entries()) {
        const auto& schema=entry.second;
        if (!schema.timeline) continue;
        lanes.push_back({std::string(cuePrefix)+schema.id,schema.title,
            ImGui::ColorConvertFloat4ToU32(commandTint(schema.rgb)),TrackStyle::Event,
            [&schema,&line](double time) {
                return Json{{"id",cueId(line)},{"type",schema.id},{"time",time},{"params",schema.parameters.defaults()}};
            },
            [](const Json& key){return key.at("id").get<std::string>();},
            [&schema,&context](Json& key,const ObserveField& observe) {
                return commandFields(context,schema.parameters,key.at("params"),observe);
            }});
    }
}
} // namespace azurerender::story
