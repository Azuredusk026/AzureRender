#pragma once
#include "reflection/Annotations.hpp"

namespace azurerender::game {

AZURE_TYPE("azure.audio-mix", 1)
struct AudioMix {
    AZURE_FIELD("主音量", 0, 1)
    float master = 1.0F;
    AZURE_FIELD("分组音量", 0, 1)
    float gain = 1.0F;
    AZURE_FIELD("静音", 0, 1)
    bool muted = false;
};

inline float outputVolume(float volume, const AudioMix* mix) noexcept {
    if (!mix) return volume;
    return mix->muted ? 0.0F : volume * mix->master * mix->gain;
}

} // namespace azurerender::game
