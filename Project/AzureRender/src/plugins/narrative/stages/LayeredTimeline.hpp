#pragma once

#include "plugins/narrative/document/StoryTimeline.hpp"

namespace azurerender::story {
const TimelineCodec& layeredTracks();
void validateTimeline(const nlohmann::json& story, const nlohmann::json& node);
void sampleTimeline(const nlohmann::json& story, const nlohmann::json& node,
                    double seconds, nlohmann::json& rows);
double lastLayeredKey(const nlohmann::json& node);
} // namespace azurerender::story
