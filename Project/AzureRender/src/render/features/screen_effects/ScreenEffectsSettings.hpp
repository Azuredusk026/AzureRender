#pragma once
#include "render/features/FeatureValue.hpp"

namespace azurerender {
// Enables are discrete. A camera must not change the phase of an authored
// transition or request a secondary camera for a disabled overlay.
struct ScreenEffectsSettings {
    static constexpr const char* kVolumeId = "azure.volume.screen-effects";
    bool blackout = true, chromatic = true, move = true, glitch = true, signal = true, frameHold = true,
         noise = true;
    float noiseOpacity = 0;

    void validate() const { feature::requireRange(noiseOpacity, 0, 1, "screenEffects.noiseOpacity"); }
    void blendFrom(const ScreenEffectsSettings& source, float weight) {
        source.validate();
        feature::blend(blackout, source.blackout, weight);
        feature::blend(chromatic, source.chromatic, weight);
        feature::blend(move, source.move, weight);
        feature::blend(glitch, source.glitch, weight);
        feature::blend(signal, source.signal, weight);
        feature::blend(frameHold, source.frameHold, weight);
        feature::blend(noise, source.noise, weight);
        feature::blend(noiseOpacity, source.noiseOpacity, weight);
    }
};
} // namespace azurerender
