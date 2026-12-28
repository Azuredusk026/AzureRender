#include "runtime/ScreenEffects.hpp"

#include "assets/image/ImageCodec.hpp"
#include "ecs/World.hpp"
#include "runtime/AssetDatabase.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace azurerender {
namespace {

template <class Effect> const Effect* strongest(const ecs::World& world) {
    const auto* candidates = world.findComponentArray<Effect>();
    if (!candidates) return nullptr;

    // Equal strengths retain dense order. The glitch camera can render before
    // its image becomes visible in the composite.
    const Effect* best = nullptr;
    for (const auto& effect : candidates->dense()) {
        bool active = effect.ratio > 0;
        if constexpr (std::is_same_v<Effect, game::ScreenGlitch>) active = active || effect.cameraActive;
        if (active && (!best || effect.ratio > best->ratio)) best = &effect;
    }
    return best;
}

} // namespace

ScreenEffectView ScreenEffectResolver::resolve(const ecs::World* world, const AssetDatabase* assets,
                                               float seconds) {
    if (!world) {
        reset();
        return {};
    }
    ScreenEffectView view;
    view.blackout = strongest<game::ScreenBlackout>(*world);
    view.chromatic = strongest<game::ScreenChromatic>(*world);
    view.move = strongest<game::ScreenMove>(*world);
    view.glitch = strongest<game::ScreenGlitch>(*world);
    view.signal = strongest<ScreenSignal>(*world);
    if (const auto* holds = world->findComponentArray<game::ScreenFrameHold>()) {
        const auto& values = holds->dense();
        view.frameHold = std::any_of(values.begin(), values.end(), [](const auto& hold) { return hold.active; });
    }

    if (const auto* sources = world->findComponentArray<game::ScreenNoise>()) {
        for (const auto& noise : sources->dense()) {
            float opacity = noise.opacity;
            if (opacity > 0 && noise.unstable > 0 && !noise.instabilityTimeline.empty()) {
                if (!assets) throw std::logic_error("Screen noise requires the active scene asset database");
                opacity *= modulation(*assets, noise, seconds);
            }
            view.noiseOpacity = std::max(view.noiseOpacity, opacity);
        }
    }
    // Keep the active set small even when a sequence continuously changes textures.
    for (auto it = curves_.begin(); it != curves_.end();) {
        if (!it->second.sampled) {
            it = curves_.erase(it);
        } else {
            it->second.sampled = false;
            ++it;
        }
    }
    return view;
}

float ScreenEffectResolver::modulation(const AssetDatabase& assets, const game::ScreenNoise& noise,
                                       float seconds) {
    if (!std::isfinite(seconds)) throw std::invalid_argument("Screen noise time must be finite");
    const auto path = assets.resolveReference(noise.instabilityTimeline);
    const auto revision = assets.fingerprintForResolvedPath(path).value_or(assets.version());
    auto found = curves_.find(path);
    if (found == curves_.end() || found->second.revision != revision) {
        Curve next;
        const auto image = decodeImageFile(path);
        if (image.width != next.values.size() || image.height != 1)
            throw std::invalid_argument("Screen noise requires a 64-by-1 instability timeline");
        const auto rgba = imageLinearRgba(image);
        for (std::size_t i = 0; i < next.values.size(); ++i)
            next.values[i] = std::clamp(rgba[i * 4], 0.F, 1.F);
        next.revision = revision;
        found = curves_.insert_or_assign(path, next).first;
    }

    // Match linear, repeating texture samples at texel centers.
    found->second.sampled = true;
    const auto& curve = found->second.values;
    const float cycle = seconds * .1F;
    const auto length = static_cast<int>(curve.size());
    const float coordinate = (cycle - std::floor(cycle)) * float(length) - .5F;
    const int left = static_cast<int>(std::floor(coordinate));
    const float weight = coordinate - float(left);
    const float a = curve[(left + length) % length];
    const float b = curve[(left + length + 1) % length];
    return 1.F - std::min(noise.unstable, 1.F) * (a + weight * (b - a));
}

} // namespace azurerender
