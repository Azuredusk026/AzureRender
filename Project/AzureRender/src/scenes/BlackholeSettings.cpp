#include "scenes/BlackholeSettings.hpp"

#include <stdexcept>

namespace azurerender {
namespace {
const SceneOption& qualityOption() {
    static const SceneOption option{
        "blackholeQuality", "--blackhole-quality", {"performance", "balanced", "cinematic"},
        static_cast<std::uint32_t>(BlackholeSettings{}.quality), 5,
        "render.blackholeQuality", "Blackhole quality: performance, balanced, cinematic"};
    return option;
}

const SceneOption& cameraOption() {
    static const SceneOption option{
        "blackholeCamera", "--blackhole-camera", {"front", "orbit-left", "high", "close", "over-shoulder"},
        static_cast<std::uint32_t>(BlackholeSettings{}.camera), 5, {}, {}};
    return option;
}

std::string_view choice(const SceneOption& option, std::uint32_t index) {
    if (index >= option.choices.size()) return "unknown";
    return option.choices[index];
}
} // namespace

void registerBlackholeSettings(SceneSettingsRegistry& registry) {
    registry.add(qualityOption());
    registry.add(cameraOption());
}

BlackholeSettings blackholeSettings(const SceneSettings& settings) {
    return {static_cast<BlackholeQuality>(qualityOption().read(settings)),
            static_cast<BlackholeCamera>(cameraOption().read(settings))};
}

void setBlackholeSettings(SceneSettings& settings, BlackholeSettings value) {
    SceneSettings next = settings;
    qualityOption().write(next, static_cast<std::uint32_t>(value.quality));
    cameraOption().write(next, static_cast<std::uint32_t>(value.camera));
    settings = std::move(next);
}

std::string_view blackholeQualityName(BlackholeQuality quality) {
    return choice(qualityOption(), static_cast<std::uint32_t>(quality));
}

std::string_view blackholeCameraName(BlackholeCamera camera) {
    return choice(cameraOption(), static_cast<std::uint32_t>(camera));
}

BlackholeQualityParameters blackholeQualityParameters(
    const BlackholeQuality quality) {
    switch (quality) {
    case BlackholeQuality::Performance: return {600, 1, 0.85F};
    case BlackholeQuality::Balanced: return {1100, 1, 0.65F};
    case BlackholeQuality::Cinematic: return {1800, 4, 0.48F};
    }
    throw std::invalid_argument("Unknown blackhole quality profile");
}

bool blackholeHistoryNeedsReset(
    const BlackholeSettings& previous,
    const BlackholeSettings& current) noexcept {
    return previous.quality != current.quality
        || previous.camera != current.camera;
}

} // namespace azurerender
