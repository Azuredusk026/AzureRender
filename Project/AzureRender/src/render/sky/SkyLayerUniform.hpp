#pragma once

#include "scene/RenderComponentSet.hpp"
#include "scene/SceneDescription.hpp"
#include "scene/SkyLayer.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender {

// The standalone sky and the mesh background share this std140 block.
struct alignas(16) SkyDetailUniform {
    std::array<float, 4> layers{}, zenith{}, horizon{}, particles{}, effects{}, tint{};
    std::array<float, 4> cloud{}, highlight{}, highCloud{}, haze{}, incident{};
};
static_assert(sizeof(SkyDetailUniform) == 11 * 16);

// Zero in right.w preserves the original shader path. Snapshot order
// breaks ties between multiple enabled layers.
inline void writeSkyLayer(const scene::SceneDescription& scene, std::array<float, 4>& right,
                          std::array<float, 4>& up, std::array<float, 4>& color,
                          SkyDetailUniform& detail, double seconds, std::uint32_t tier) {
    for (const auto& node : scene.nodes) {
        if (!node.renderComponents) continue;
        const auto* layer = node.renderComponents->get<scene::SkyLayer>();
        if (!layer || !layer->enabled) continue;
        right[3] = 1.F + layer->cloudCoverage;
        up[3] = layer->horizon;
        color[3] = layer->starIntensity;
        const auto pack = [](const auto& rgb, float value) {
            return std::array<float, 4>{rgb[0], rgb[1], rgb[2], value};
        };
        // The shader advances by whole periods of the particle lattice.
        // Wrapping on the host keeps subpixel precision over long sessions.
        double cycles = (layer->particleKind || layer->aurora > 0.F) && std::isfinite(seconds)
            ? seconds * (layer->particleSpeed / 256.) : 0.;
        detail.layers = {layer->cloudDepth, layer->cloudSoftness, layer->starClustering, layer->starDensity};
        detail.zenith = pack(layer->zenithColor, layer->gradientMix);
        detail.horizon = pack(layer->horizonColor, layer->cityLights);
        detail.particles = {float(layer->particleKind), layer->particleDensity, layer->particleSize, layer->wind};
        detail.effects = {layer->aurora, float(layer->seed), float(cycles - std::floor(cycles)),
                          float(std::min(tier, 2U))};
        // Older players fill this lane with zero. Keep zero neutral when
        // replacing only the background shader in a shared export directory.
        detail.tint = pack(layer->particleTint, layer->backgroundScale - 1.F);
        detail.cloud = pack(layer->cloudColor, layer->cloudLighting);
        detail.highlight = pack(layer->cloudHighlightColor, layer->cloudSunHighlightFalloff);
        detail.highCloud = pack(layer->highAltitudeCloudColor, layer->cloudBankHeight);
        detail.haze = pack(layer->hazeColor, layer->cloudBankVariation);
        detail.incident = pack(layer->cloudLightDirection, layer->cloudBankOpacity);
        break;
    }
}

} // namespace azurerender
