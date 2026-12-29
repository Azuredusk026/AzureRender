#include "runtime/ScreenEffects.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "render/features/screen_effects/ScreenEffectsSettings.hpp"
#include "runtime/ScreenCameraSource.hpp"
#include "runtime/Level.hpp"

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
                                               float seconds, const FeatureSettingsBag* settings) {
    if (!world) {
        reset();
        return {};
    }
    const auto* effects = settings ? settings->find<ScreenEffectsSettings>() : nullptr;
    if (effects) effects->validate();
    ScreenEffectView view;
    if (!effects || effects->blackout) view.blackout = strongest<game::ScreenBlackout>(*world);
    if (!effects || effects->chromatic) view.chromatic = strongest<game::ScreenChromatic>(*world);
    if (!effects || effects->move) view.move = strongest<game::ScreenMove>(*world);
    if (!effects || effects->glitch) view.glitch = strongest<game::ScreenGlitch>(*world);
    if (!effects || effects->signal) view.signal = strongest<ScreenSignal>(*world);
    if (const auto* holds = world->findComponentArray<game::ScreenFrameHold>();
        holds && (!effects || effects->frameHold)) {
        const auto& values = holds->dense();
        view.frameHold = std::any_of(values.begin(), values.end(), [](const auto& hold) { return hold.active; });
    }

    if (effects && effects->noise) view.noiseOpacity = effects->noiseOpacity;
    if (const auto* sources = world->findComponentArray<game::ScreenNoise>();
        sources && (!effects || effects->noise)) {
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

ScreenEffectInputs ScreenEffectResolver::snapshot(const ecs::World* world, const AssetDatabase* assets,
                                                   float seconds, const FeatureSettingsBag* settings) {
    const auto view = resolve(world, assets, seconds, settings);
    const auto path = [assets](const std::string& reference) {
        if (!assets) throw std::logic_error("Screen texture input requires an asset database");
        return assets->resolveReference(reference);
    };
    ScreenEffectInputs result;
    result.frameHold = view.frameHold;
    result.noiseOpacity = view.noiseOpacity;
    if (const auto* x = view.blackout)
        result.blackout = ScreenEffectInputs::Blackout{path(x->ramp), path(x->timeline), x->ratio, x->blind,
            x->unstable, x->length, x->dotScale, x->speed, x->blindTop, x->blindBottom};
    if (const auto* x = view.chromatic)
        result.chromatic = ScreenEffectInputs::Chromatic{path(x->noise), path(x->timeline), x->ratio,
            x->unstable, x->filamentScale, x->rage};
    if (const auto* x = view.move)
        result.move = ScreenEffectInputs::Move{path(x->bands), path(x->instability), path(x->flow),
            path(x->timeline), x->ratio, x->speed, x->unstable};
    if (const auto* x = view.glitch)
        result.glitch = ScreenEffectInputs::Glitch{x->ratio > 0 ? path(x->timeline) : std::filesystem::path{},
            x->ratio, x->length, x->dotScale, x->speed, x->unstable, x->cameraActive, x->fieldOfView,
            x->nearPlane, x->farPlane};
    if (const auto* x = view.signal)
        result.signal = ScreenEffectInputs::Signal{path(x->ramp), path(x->ramp2), path(x->flow),
            path(x->timeline), x->parameters(seconds)};
    return result;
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

CameraTargetViews::Requests ScreenCameraSource::preload(const Level& level) {
    const auto usesTarget = [](const auto& node) { return node.second.contains("azure.screen-glitch"); };
    if (!std::any_of(level.components.begin(), level.components.end(), usesTarget)) return {};
    return {{color, resolution}};
}

CameraTargetViews::Requests ScreenCameraSource::collect(const ScreenEffectInputs& effects, const RenderCamera& view,
                                                       const RendererProfile& profile) {
    if (!profile.enables("screen-glitch") || !effects.glitch) return {};
    const auto& layer = *effects.glitch;
    CameraTextureRequest request{color, resolution};
    request.sample = layer.ratio > 0;
    if (layer.cameraActive) {
        request.camera = view;
        auto& camera = request.camera->view;
        camera.referenceCalibration.reset();
        camera.projection = CameraProjectionKind::Perspective;
        camera.projectionOffsetX = camera.projectionOffsetY = 0.F;
        camera.fov = layer.fieldOfView * .017453292519943295F;
        camera.nearPlane = layer.nearPlane;
        camera.farPlane = layer.farPlane;
    }
    return {std::move(request)};
}

std::optional<ScreenSample> ScreenCameraSource::sample(const CameraTargetViews::Samples& samples) {
    const auto found = samples.find(color);
    if (found == samples.end()) return std::nullopt;
    return ScreenSample{found->second.view, found->second.resource};
}

} // namespace azurerender
