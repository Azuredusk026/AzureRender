#include "extensions/SceneSettings.hpp"
#include "scenes/BlackholeSettings.hpp"

namespace azurerender {

const SceneSettingsRegistry& builtinSceneSettings() {
    static const auto registry = [] {
        SceneSettingsRegistry result;
        registerBlackholeSettings(result);
        return result;
    }();
    return registry;
}

} // namespace azurerender
