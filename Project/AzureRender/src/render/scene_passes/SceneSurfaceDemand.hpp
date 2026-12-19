#pragma once

#include "render/scene_passes/SceneSurfaceOverlays.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace azurerender {

// One scan over every loaded material, including meshes outside the current view.
// Program selection is independent of the order in which draws will be submitted.
struct SceneSurfaceDemand {
    struct Stencil {
        AssetMaterial::MaterialStencil state;
        bool additive;
        bool vertexColor;
    };
    static constexpr unsigned maxStencilVariants = 32;

    void include(const LoadedAsset& asset);

    bool displayMask{}, projectedSurface{};
    bool blend{}, vertexColorBlend{}, additive{}, vertexColorAdditive{};
    bool earlyReadOnly{}, earlyLit{}, multiply{}, multiplyDepth{}, sceneTint{};
    std::array<bool, 2> refraction{}; // single-sided, double-sided
    std::optional<std::uint32_t> blendClass;
    std::uint32_t blendIntersection = UINT32_MAX, blendUnion = 0;
    SceneSurfaceOverlays::Demand overlays;
    std::vector<Stencil> stencils;
    // Keys mirror the corresponding ScenePipelineResources::Surfaces dimensions.
    std::set<std::tuple<bool, bool, bool>> earlyUnlit; // additive, inclusive depth, vertex color
    std::set<std::pair<bool, bool>> history;          // inclusive depth, vertex color
};

} // namespace azurerender
