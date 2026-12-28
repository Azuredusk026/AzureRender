#pragma once
#include "reflection/Annotations.hpp"
#include <cstdint>

namespace azurerender::game {

AZURE_TYPE("azure.audio-mix", 1)
struct AudioMix {
    AZURE_FIELD("主音量", 0, 1)
    float master = 1.0F;
    AZURE_FIELD("分组音量", 0, 1)
    float gain = 1.0F;
    AZURE_FIELD("静音", 0, 1)
    bool muted = false;
    AZURE_FIELD("音高倍率", 0.25, 4)
    float pitch = 1.0F;
    AZURE_FIELD("低通截止频率", 0, 20000)
    AZURE_FIELD_EDITOR("Hz", 0, false)
    std::uint32_t lowPassHz = 0;
    AZURE_FIELD("高通截止频率", 0, 20000)
    AZURE_FIELD_EDITOR("Hz", 0, false)
    std::uint32_t highPassHz = 0;
    AZURE_FIELD("采集振幅包络", 0, 1)
    bool meter = false;
};

inline float outputVolume(float volume, const AudioMix* mix) noexcept {
    if (!mix) return volume;
    return mix->muted ? 0.0F : volume * mix->master * mix->gain;
}

} // namespace azurerender::game
