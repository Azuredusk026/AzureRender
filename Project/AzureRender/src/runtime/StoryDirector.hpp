#pragma once
#include <string>

namespace azurerender::game {
// Playback belongs to the narrative plugin. The scene stores only authoring data.
struct StoryDirector {
    static constexpr auto type = "azure.story-director";
    std::string storyAsset;
    bool playOnAwake = true;
    std::string entryNode;
    bool enabled = true;
};
} // namespace azurerender::game
