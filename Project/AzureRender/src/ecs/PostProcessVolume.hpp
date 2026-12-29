#pragma once

#include "ecs/World.hpp"
#include "render/RenderSettings.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace azurerender::ecs {

struct PostProcessVolumeComponent {
    static constexpr const char* kTypeId = "azure.post-process";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = false;
    std::int32_t priority = 0;
    float exposureEv = 0.0F;
    float saturation = 1.0F;
    float contrast = 1.0F;
    std::array<float, 3> tint{1.0F, 1.0F, 1.0F};
    std::array<float, 3> lift{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gamma{1.0F, 1.0F, 1.0F};
    bool bloomEnabled = true;
    float bloomThreshold = 1.05F;
    float bloomStrength = 0.16F;
    float vignetteStrength = 0.0F;
    float vignetteInner = 0.45F;
    float vignetteOuter = 1.15F;
    float weight = 1.F;
    float startSeconds = 0, durationSeconds = 0, fadeInSeconds = 0, fadeOutSeconds = 0, periodSeconds = 0;
    bool overrideWhiteBalance = false;
    float whiteBalanceTemperature = 0, whiteBalanceTint = 0;
    bool overrideLutContribution = false;
    float lutContribution = 1.F;
    bool overrideBloomShape = false;
    float bloomSoftKnee = 0, bloomScatter = .6F;

    // World-space metres, independent of the owning entity's transform.
    enum class Shape : std::int32_t { Global = 0, Box = 1, Sphere = 2 };
    Shape shape = Shape::Global;
    std::array<float, 3> center{};
    std::array<float, 3> halfExtents{1, 1, 1};
    float radius = 1.F;
    float blendDistance = 1.F;

    // -1 preserves the original full grade and its three opt-in sections.
    // An explicit mask is sparse, so a spatial exposure cannot erase a lower grade.
    enum Channel : std::int32_t {
        Exposure = 1 << 0, Saturation = 1 << 1, Contrast = 1 << 2, Gain = 1 << 3,
        Lift = 1 << 4, Gamma = 1 << 5, Vignette = 1 << 6, Inner = 1 << 7, Outer = 1 << 8,
        Temperature = 1 << 9, BalanceTint = 1 << 10, Lut = 1 << 11, Threshold = 1 << 12,
        Knee = 1 << 13, Scatter = 1 << 14, Energy = 1 << 15, Curve = 1 << 16, Dispersion = 1 << 17,
        Vibrance = 1 << 18
    };
    static constexpr std::int32_t kAllChannels = (Vibrance << 1) - 1;
    std::int32_t channelMask = -1;
    std::int32_t toneMode = 2; // 0 disabled, 1 neutral, 2 ACES
    float fringeGreen = 0, fringeBlue = 0;
    float vibrance = 0;
    bool affects(Channel channel, bool legacy = true) const noexcept {
        return channelMask == -1 ? legacy : (channelMask & channel) != 0;
    }
};

inline bool validVolumeWindow(const PostProcessVolumeComponent& v) noexcept {
    for (const float t : {v.startSeconds, v.durationSeconds, v.fadeInSeconds, v.fadeOutSeconds, v.periodSeconds})
        if (!std::isfinite(t) || t < 0 || t > 604800.F) return false;
    if (v.periodSeconds > 0 && (v.durationSeconds > v.periodSeconds || v.startSeconds >= v.periodSeconds))
        return false;
    const float length = v.durationSeconds > 0 ? v.durationSeconds : v.periodSeconds;
    return length > 0 ? v.fadeInSeconds + v.fadeOutSeconds <= length : v.fadeOutSeconds == 0;
}

// Stateless evaluation makes seeking, fixed-step captures and paused gameplay deterministic.
inline float postProcessWeight(const PostProcessVolumeComponent& v, double seconds,
                               const std::optional<std::array<float, 3>>& observer = std::nullopt) noexcept {
    if (!v.enabled || v.channelMask == 0 || v.channelMask < -1 || v.channelMask > v.kAllChannels ||
        !std::isfinite(v.weight) || v.weight <= 0 || v.weight > 1 ||
        !std::isfinite(seconds) || !validVolumeWindow(v)) return 0;
    double elapsed = seconds - v.startSeconds;
    if (v.periodSeconds > 0) {
        elapsed = std::fmod(elapsed, v.periodSeconds);
        if (elapsed < 0) elapsed += v.periodSeconds;
    }
    const double length = v.durationSeconds > 0 ? v.durationSeconds : v.periodSeconds;
    if (elapsed < 0 || (length > 0 && elapsed >= length)) return 0;
    const auto smooth = [](double x) { return static_cast<float>(x * x * (3 - 2 * x)); };
    float weight = v.weight;
    if (v.fadeInSeconds > 0 && elapsed < v.fadeInSeconds)
        weight *= smooth(elapsed / v.fadeInSeconds);
    else if (v.fadeOutSeconds > 0 && length - elapsed < v.fadeOutSeconds)
        weight *= smooth((length - elapsed) / v.fadeOutSeconds);

    using Shape = PostProcessVolumeComponent::Shape;
    if (v.shape == Shape::Global) return weight;
    if (!observer || (v.shape != Shape::Box && v.shape != Shape::Sphere) ||
        !std::isfinite(v.blendDistance) || v.blendDistance < 0 ||
        !std::isfinite(v.radius) || v.radius <= 0) return 0;

    // The box uses the closest point on its surface, including edges and corners.
    double squared = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        if (!std::isfinite((*observer)[i]) || !std::isfinite(v.center[i]) ||
            !std::isfinite(v.halfExtents[i]) || v.halfExtents[i] <= 0) return 0;
        double delta = std::abs(static_cast<double>((*observer)[i]) - v.center[i]);
        if (v.shape == Shape::Box) delta = std::max(0.0, delta - v.halfExtents[i]);
        squared += delta * delta;
    }
    const double distance = std::sqrt(squared) - (v.shape == Shape::Sphere ? v.radius : 0.F);
    if (distance <= 0) return weight;
    if (distance >= v.blendDistance) return 0;
    return weight * smooth(1 - distance / v.blendDistance);
}

inline void blendPostProcessVolume(RenderSettings& settings, const PostProcessVolumeComponent& v, float weight,
                                   float defaultScatter) noexcept {
    const auto mix = [weight](float& base, float value, float lo, float hi) {
        if (!std::isfinite(value)) return;
        const float target = std::clamp(value, lo, hi);
        base = weight == 1 ? target : base + weight * (target - base);
    };
    auto& grade = settings.grade;
    using V = PostProcessVolumeComponent;
    if (v.affects(V::Exposure)) mix(grade.exposureEv, v.exposureEv, -8, 8);
    if (v.affects(V::Saturation)) mix(grade.saturation, v.saturation, 0, 2);
    if (v.affects(V::Vibrance, false)) mix(grade.vibrance, v.vibrance, -2, 3);
    if (v.affects(V::Contrast)) mix(grade.contrast, v.contrast, 0, 2);
    for (std::size_t i = 0; i < 3; ++i) {
        if (v.affects(V::Gain)) mix(grade.tint[i], v.tint[i], 0, 2);
        if (v.affects(V::Lift)) mix(grade.lift[i], v.lift[i], -1, 1);
        if (v.affects(V::Gamma)) mix(grade.gamma[i], v.gamma[i], .2F, 4);
    }
    if (v.affects(V::Vignette)) mix(grade.vignetteStrength, v.vignetteStrength, 0, 1);
    if (v.affects(V::Inner)) mix(grade.vignetteInner, v.vignetteInner, 0, 2);
    if (v.affects(V::Outer)) mix(grade.vignetteOuter, v.vignetteOuter, .05F, 3);
    if (v.affects(V::Temperature, v.overrideWhiteBalance))
        mix(grade.whiteBalance[0], v.whiteBalanceTemperature, -100, 100);
    if (v.affects(V::BalanceTint, v.overrideWhiteBalance))
        mix(grade.whiteBalance[1], v.whiteBalanceTint, -100, 100);
    if (v.affects(V::Lut, v.overrideLutContribution)) mix(grade.lutContribution, v.lutContribution, 0, 1);
    if (v.affects(V::Curve, false) && weight >= .5F) {
        grade.toneMappingEnabled = v.toneMode != 0;
        if (v.toneMode) grade.toneCurve = v.toneMode == 1 ? ToneCurve::Neutral : ToneCurve::Aces;
    }
    if (v.affects(V::Dispersion, false)) {
        mix(grade.lensDispersion[0], v.fringeGreen, -.05F, .05F);
        mix(grade.lensDispersion[1], v.fringeBlue, -.05F, .05F);
    }
    auto& bloom = settings.bloom;
    if (v.affects(V::Threshold)) mix(bloom.threshold, v.bloomThreshold, 0, 8);
    if (v.affects(V::Knee, v.overrideBloomShape))
        mix(bloom.softKnee, v.bloomSoftKnee, 0, 1);
    if (v.affects(V::Scatter, v.overrideBloomShape)) {
        if (std::isfinite(v.bloomScatter)) {
            float scatter = bloom.scatter.value_or(defaultScatter);
            mix(scatter, v.bloomScatter, 0, 1);
            bloom.scatter = scatter;
        }
    }
    if (!v.affects(V::Energy)) return;
    // Fade the emitted energy, not the enable flag. Keep authored strength at
    // the fully disabled endpoint so a later explicit toggle is reversible.
    if (weight == 1 || bloom.enabled == v.bloomEnabled) {
        bloom.enabled = v.bloomEnabled;
        mix(bloom.strength, v.bloomStrength, 0, 2);
    } else {
        if (!bloom.enabled) bloom.strength = 0;
        mix(bloom.strength, v.bloomEnabled ? v.bloomStrength : 0.F, 0, 2);
        bloom.enabled = bloom.strength > 0;
    }
}

inline bool applyActivePostProcessVolume(const World& world, RenderSettings& settings, double seconds = 0,
                                         float defaultScatter = .6F,
                                         std::optional<std::array<float, 3>> observer = std::nullopt) {
    const auto* volumes = world.findComponentArray<PostProcessVolumeComponent>();
    if (!volumes) return false;
    struct Entry {
        const PostProcessVolumeComponent* volume;
        Entity entity;
        float weight;
    };
    const auto weaker = [](const Entry& a, const Entry& b) {
        return a.volume->priority == b.volume->priority ? a.entity > b.entity
                                                       : a.volume->priority < b.volume->priority;
    };
    // Keep the legacy full-weight winner allocation-free. A full layer covers
    // all weaker grades, even if those grades have animated weights.
    Entry base{};
    std::vector<Entry> overlays;
    for (std::size_t i = 0; i < volumes->dense().size(); ++i) {
        const auto& v = volumes->dense()[i];
        const auto entity = volumes->entities()[i];
        if (!v.enabled || !world.valid(entity)) continue;
        const Entry entry{&v, entity, postProcessWeight(v, seconds, observer)};
        if (!entry.weight) continue;
        if (entry.weight == 1 && v.channelMask == -1 &&
            !v.overrideWhiteBalance && !v.overrideBloomShape && !v.overrideLutContribution) {
            if (!base.volume || weaker(base, entry)) base = entry;
        } else {
            overlays.push_back(entry);
        }
    }
    if (overlays.empty()) {
        if (!base.volume) return false;
        blendPostProcessVolume(settings, *base.volume, 1, defaultScatter);
        return true;
    }
    if (base.volume) overlays.push_back(base);
    std::sort(overlays.begin(), overlays.end(), weaker);
    for (const auto& entry : overlays)
        blendPostProcessVolume(settings, *entry.volume, entry.weight, defaultScatter);
    return true;
}

}  // namespace azurerender::ecs
