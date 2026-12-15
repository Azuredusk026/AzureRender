#pragma once

#include "extensions/SceneSettings.hpp"

namespace azurerender {

enum class BlackholeQuality : std::uint32_t {
    Performance = 0,
    Balanced = 1,
    Cinematic = 2,
};

enum class BlackholeCamera : std::uint32_t {
    Front = 0,
    OrbitLeft = 1,
    High = 2,
    Close = 3,
    OverShoulder = 4,
};

struct BlackholeSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;
    BlackholeQuality quality = BlackholeQuality::Cinematic;
    BlackholeCamera camera = BlackholeCamera::Front;
};

struct BlackholeQualityParameters {
    std::uint32_t maxTraceSteps;
    std::uint32_t samplesPerPixel;
    float nearStepScale;
};

[[nodiscard]] std::string_view blackholeQualityName(BlackholeQuality quality);
[[nodiscard]] std::string_view blackholeCameraName(BlackholeCamera camera);
[[nodiscard]] BlackholeQualityParameters blackholeQualityParameters(
    BlackholeQuality quality);
[[nodiscard]] bool blackholeHistoryNeedsReset(
    const BlackholeSettings& previous,
    const BlackholeSettings& current) noexcept;
void registerBlackholeSettings(SceneSettingsRegistry& registry);
BlackholeSettings blackholeSettings(const SceneSettings& settings);
void setBlackholeSettings(SceneSettings& settings, BlackholeSettings value);

} // namespace azurerender
