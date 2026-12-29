#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "render/SurfaceRadianceCache.hpp"

namespace azurerender {
struct ReferenceVisibility {
    CharacterResource materialIds;
    RenderGraph::PassId producer;

    void use(RenderGraph& graph, RenderGraph::PassId pass) const {
        // The visibility owner transitions its RG8 output inside the command pass.
        graph.dependsOn(pass, producer);
        graph.use(pass, materialIds, RenderGraphUsage::Sampled, false);
    }
};

// Immutable inputs shared by opaque and transparent recording. The graph
// keeps attachment ownership, while the board carries only view-local ids.
struct MeshSurfaceSnapshot {
    std::optional<ReferenceVisibility> visibility;
    std::array<CharacterResource, 3> sources{};
    std::array<std::optional<CharacterResource>, 3> singlePass{};
    std::array<CharacterResource, SurfaceRadianceCache::kAttachments> radiance{};
    std::optional<CharacterResource> statistics, storage;
    std::optional<RenderGraph::PassId> preserved;
};

inline constexpr RenderGraphKey<MeshSurfaceSnapshot> meshSurfaceSnapshot{"mesh.surface-snapshot"};
void declareSurfaceReads(RenderGraph&, RenderGraph::PassId, const SceneGraphResources&,
                         const RenderGraphBlackboard&, const std::optional<ReferenceVisibility>&);

} // namespace azurerender
