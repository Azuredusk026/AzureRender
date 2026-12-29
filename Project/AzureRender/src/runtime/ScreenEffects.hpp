#pragma once

#include "ecs/GameComponents.hpp"
#include "runtime/ScreenSignal.hpp"
#include "render/features/screen_effects/ScreenEffectInputs.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <unordered_map>

namespace azurerender {

class AssetDatabase;
class FeatureSettingsBag;
namespace ecs {
class World;
}

// Borrowed for synchronous recording. Do not retain past the next world mutation.
struct ScreenEffectView {
    const game::ScreenBlackout* blackout = nullptr;
    const game::ScreenChromatic* chromatic = nullptr;
    const game::ScreenMove* move = nullptr;
    const game::ScreenGlitch* glitch = nullptr;
    const ScreenSignal* signal = nullptr;
    float noiseOpacity = 0;
    bool frameHold = false;
};

class ScreenEffectResolver {
  public:
    // A null world disables all effects, including frame hold on diagnostic views.
    [[nodiscard]] ScreenEffectView resolve(const ecs::World*, const AssetDatabase*, float seconds,
                                           const FeatureSettingsBag* settings = nullptr);
    [[nodiscard]] ScreenEffectInputs snapshot(const ecs::World*, const AssetDatabase*, float seconds,
                                              const FeatureSettingsBag* settings = nullptr);
    void reset() noexcept { curves_.clear(); }

  private:
    struct Curve {
        std::array<float, 64> values{};
        std::uint64_t revision = 0;
        bool sampled = false;
    };
    std::unordered_map<std::filesystem::path, Curve> curves_;
    float modulation(const AssetDatabase& assets, const game::ScreenNoise& noise, float seconds);
};

} // namespace azurerender
