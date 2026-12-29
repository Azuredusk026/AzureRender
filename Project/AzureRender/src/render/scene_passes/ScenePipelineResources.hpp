#pragma once

#include "assets/GltfLoader.hpp"
#include "rhi/Rhi.hpp"

#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender {

// Owns the graphics handles delivered by a completed creation batch.
// The backend outlives this object. All frame slots retire before reset().
class ScenePipelineResources final {
public:
    using Facing = std::array<VkPipeline, 4>;
    using Culling = std::array<VkPipeline, 3>;
    using Pair = std::array<VkPipeline, 2>;
    struct Stencil {
        AssetMaterial::MaterialStencil state;
        bool additive = false, vertexColor = false;
        Facing facing{};
    };
    struct Surfaces {
        Facing opaque{}, blend{}, vertexColorBlend{}, additive{}, vertexColorAdditive{};
        Facing multiply{}, multiplyDepth{};
        Pair tint{};
        std::vector<Stencil> ordered;
        // [additive][depthLessOrEqual][vertexColor][facing]
        std::array<std::array<std::array<Facing, 2>, 2>, 2> unlitEarly{};
        // [depthLessOrEqual][vertexColor][facing]
        std::array<std::array<Facing, 2>, 2> history{};
    };
    struct Depth {
        Facing overlay{};
        Culling snapshotOnly{}, snapshotCoverage{}, snapshotPrefill{}, mainPrefill{};
        Culling snapshotCovered{}, mainCovered{};
        std::array<Culling, 3> reference{}, visibility{};
        std::array<Pair, 2> outline{};
    };
    struct Outline {
        VkPipeline normal{}, mirrored{}, depth{}, depthMirrored{};
        VkPipeline mask{}, maskMirrored{}, maskDoubleSided{};
        Culling maskCoverage{};
        Pair coverage{}, depthCoverage{};
        Pair resolvedColor{}, resolvedCoverage{};
    };
    struct Shadows {
        VkPipeline shaded{}, depth{}, coverage{};
        VkPipeline object{}, objectDepth{}, objectCoverage{};
    };
    struct View {
        VkPipelineLayout layout{}, resolveLayout{};
        Surfaces surfaces;
        Depth depth;
        Outline outline;
        Shadows shadows;
        VkPipeline background{}, snapshotBackground{}, materialSky{}, snapshotSky{}, resolve{};
    };

    ScenePipelineResources() = default;
    ~ScenePipelineResources() { reset(); }
    ScenePipelineResources(const ScenePipelineResources&) = delete;
    ScenePipelineResources& operator=(const ScenePipelineResources&) = delete;

    static void validate(const View& pending) {
        if (!pending.layout || (pending.resolve && !pending.resolveLayout))
            throw std::logic_error("Missing scene pipeline layout");
    }

    // Populate is synchronous. It retires dependent variants before propagating
    // an error. Pending storage never aliases the read-only recording view.
    template<class Populate> void build(rhi::IRhi& backend, Populate populate) {
        if (building_ || backend_) throw std::logic_error("Scene pipeline batch already active");
        View pending{};
        building_ = true;
        try {
            populate(pending);
            validate(pending);
            view_ = std::move(pending);
            backend_ = &backend;
        } catch (...) {
            release(backend, pending);
            building_ = false;
            throw;
        }
        building_ = false;
    }

    const View& view() const noexcept { return view_; }
    bool ready() const noexcept { return backend_ != nullptr; }
    void reset() noexcept;

private:
    static void release(rhi::IRhi&, View&) noexcept;
    View view_{};
    rhi::IRhi* backend_{};
    bool building_{};
};
} // namespace azurerender
