#pragma once

#include "render/FeatureSettingsBag.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {

// Runtime-only program selection for mesh feature preparation. A typed view
// snapshot keeps parallel preparation independent of other views and devices.
struct SceneProgramSettings {
    static constexpr const char* key = "azure.render.scenePrograms";
    std::string directory;
    std::shared_ptr<const void> lease;
    // The untagged key is used by the mesh decoder on subsequent asset scans.
    std::string sourceKey;

    void apply(RenderSettings& settings) const {
        auto values = settings.featureSettings ? std::make_shared<FeatureSettingsBag>(*settings.featureSettings)
                                               : std::make_shared<FeatureSettingsBag>();
        values->getOrAdd(key, *this) = *this;
        settings.featureSettings = std::move(values);
    }
    static const SceneProgramSettings* get(const RenderSettings* settings) {
        return settings && settings->featureSettings
            ? settings->featureSettings->find<SceneProgramSettings>(key) : nullptr;
    }
};
} // namespace azurerender
