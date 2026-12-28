#pragma once

#include "scene/RenderComponentSet.hpp"
#include "scene/SceneDescription.hpp"
#include "scene/SkyLayer.hpp"

namespace azurerender {

// The sky ray uses only xyz. Zero in right.w preserves the original shader
// path and the layout of every surface camera descriptor. Snapshot order
// breaks ties between multiple enabled layers.
inline void writeSkyLayer(const scene::SceneDescription& scene, std::array<float, 4>& right,
                          std::array<float, 4>& up, std::array<float, 4>& color) {
    for (const auto& node : scene.nodes) {
        if (!node.renderComponents) continue;
        const auto* layer = node.renderComponents->get<scene::SkyLayer>();
        if (!layer || !layer->enabled) continue;
        right[3] = 1.F + layer->cloudCoverage;
        up[3] = layer->horizon;
        color[3] = layer->starIntensity;
        break;
    }
}

} // namespace azurerender
