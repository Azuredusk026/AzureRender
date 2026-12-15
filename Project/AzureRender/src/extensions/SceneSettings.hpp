#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace azurerender {

// A snapshot owns only authored, non-default values. Copies never share mutable state.
class SceneSettings {
    friend struct SceneOption;
    friend class SceneSettingsRegistry;
    std::vector<std::pair<std::string, std::uint32_t>> values_;
};

struct SceneOption {
    std::string field;
    std::string flag;
    std::vector<std::string> choices;
    std::uint32_t defaultValue;
    std::uint32_t sinceVersion;
    std::string overlayKey;
    std::string description;

    std::uint32_t read(const SceneSettings& settings) const;
    void write(SceneSettings& settings, std::uint32_t value) const;
    void parse(SceneSettings& settings, std::string_view value) const;
    std::string alternatives() const;
};

class SceneSettingsRegistry {
public:
    void add(SceneOption option);
    const std::vector<SceneOption>& options() const noexcept { return options_; }
    const SceneOption* findFlag(std::string_view flag) const;
    void validate(const SceneSettings& settings) const;
    void migrate(SceneSettings& settings, std::uint32_t sourceVersion) const;
private:
    std::vector<SceneOption> options_;
};

// Composition is provided by the host. Registration order is the .azscene field order.
const SceneSettingsRegistry& builtinSceneSettings();

} // namespace azurerender
