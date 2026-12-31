#pragma once
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/FeatureCameraStack.hpp"
#include "render/RenderGraph.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "scenes/mesh/MeshRecording.hpp"
#include <memory>
#include <optional>

namespace azurerender {
using CharacterResource = RenderGraph::ResourceId;

namespace mesh {
inline CharacterResource importHostStorage(RenderGraph& graph, const std::string& name, const rhi::GpuBuffer& buffer) {
    rhi::BufferBarrierDesc initial{};
    initial.buffer = buffer.buffer;
    initial.size = buffer.size;
    initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    return graph.importBuffer(name, initial);
}
} // namespace mesh

struct CharacterGeometryBindings {
    std::shared_ptr<const mesh::MeshRecording> context;
    std::shared_ptr<const SceneInstanceSnapshot> instances;
    std::vector<CharacterResource> vertices, indices;
    CharacterResource joints, instanceData, morphTargets, morphWeights;
    std::optional<CharacterResource> skinned;
    void use(RenderGraph &, RenderGraph::PassId, bool instanceDataNeeded) const;
};
struct MeshDepthCommands {
    std::optional<CharacterResource> indirect, ready, radianceSelected;
    void use(RenderGraph& graph, RenderGraph::PassId main) const {
        if (indirect) graph.use(main, *indirect, RenderGraphUsage::IndirectBuffer, false);
        if (ready) graph.read(main, *ready);
        if (radianceSelected) graph.use(main, *radianceSelected, RenderGraphUsage::IndirectBuffer, false);
    }
};

inline constexpr RenderGraphKey<std::optional<CharacterResource>> meshIndirectDraws{"mesh.indirect"};
struct CharacterSceneBuffers {
    CharacterResource lights, clusterHeaders, clusterIndices;
    std::optional<CharacterResource> transparentIndices;
    std::optional<CharacterResource> irradiance;
};
inline constexpr RenderGraphKey<CharacterSceneBuffers> sceneBuffers{"character.scene-buffers"};

struct CharacterShadowOutputs {
    std::optional<CharacterResource> bounds, objectRecords, objectAtlas;
    RenderGraph::PassId shadowReady;
    std::optional<rhi::BufferBarrierDesc> historyReadback;
};
struct CharacterFogOutputs {
    std::optional<CharacterResource> parameters, volume;
};
struct CharacterReflectionInputs {
    CharacterResource depthAttachment, sampledDepth, color;
    std::optional<CharacterResource> transparentIndices;
};

inline constexpr RenderGraphKey<CharacterGeometryBindings> characterGeometry{"mesh.geometry.v2"};
inline constexpr RenderGraphKey<bool> reuseShadowDepth{"mesh.reuse-shadow"};
inline constexpr RenderGraphKey<CharacterShadowOutputs> characterShadow{"character.shadow"};
inline constexpr RenderGraphKey<CharacterFogOutputs> characterFog{"character.fog"};
inline constexpr RenderGraphKey<std::optional<CharacterResource>> characterOutline{"character.outline-mask"};
inline constexpr RenderGraphKey<FeatureCameraTarget> planarCamera{"mesh.planar-camera"};
inline constexpr RenderGraphKey<std::optional<CharacterResource>> planarRadiance{"mesh.planar-radiance"};
inline constexpr RenderGraphKey<CharacterReflectionInputs> characterReflectionInputs{
    "character.reflection-inputs"};
inline constexpr RenderGraphKey<std::optional<CharacterResource>> characterReflection{
    "character.filtered-reflection"};

namespace mesh {
inline std::optional<CharacterResource> optionalResource(
    const RenderGraphBlackboard& view, RenderGraphKey<std::optional<CharacterResource>> key) {
    if (const auto* resource = view.find(key)) return *resource;
    return {};
}
}
} // namespace azurerender
