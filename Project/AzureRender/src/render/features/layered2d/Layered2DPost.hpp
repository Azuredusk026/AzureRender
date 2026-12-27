#pragma once

#include "assets/Layered2DState.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {

// Apply only authored properties to the current frame, after scene volumes and
// before a workbench draft. Never retain this frame's settings as the next base.
inline void applyLayered2DPost(const Layered2DState& state, RenderSettings& settings) {
    const auto& post = state.post;
    auto& grade = settings.grade;
    if (post.exposure) grade.exposureEv = *post.exposure;
    if (post.saturation) grade.saturation = *post.saturation;
    if (post.contrast) grade.contrast = *post.contrast;
    if (post.tint) grade.tint = *post.tint;
    if (post.lift) grade.lift = *post.lift;
    if (post.gamma) grade.gamma = *post.gamma;
    if (post.whiteBalance) grade.whiteBalance = *post.whiteBalance;
    if (post.lutContribution) grade.lutContribution = *post.lutContribution;
    if (post.vignetteStrength) grade.vignetteStrength = *post.vignetteStrength;
    if (post.lensRain) settings.lens.rain = *post.lensRain;
    if (post.lensRipple) settings.lens.ripple = *post.lensRipple;
    if (post.lensRadius) settings.lens.radius = *post.lensRadius;
    if (post.lensWeatherFirst) settings.lens.weatherFirst = *post.lensWeatherFirst;
    if (post.layeredLight) settings.layered.light = *post.layeredLight;
    if (post.layeredWeather) settings.layered.weather = *post.layeredWeather;
    if (post.layeredBlur) settings.layered.blur = *post.layeredBlur;
    auto& bloom = settings.bloom;
    if (post.bloomSoftKnee) bloom.softKnee = *post.bloomSoftKnee;
    if (post.bloomScatter) bloom.scatter = *post.bloomScatter;
    if (post.bloomThreshold) bloom.threshold = *post.bloomThreshold;
    if (post.bloomStrength) {
        bloom.strength = *post.bloomStrength;
        bloom.enabled = bloom.strength > 0.F;
    }
}

} // namespace azurerender
