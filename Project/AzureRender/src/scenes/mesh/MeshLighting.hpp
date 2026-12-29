#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/IrradianceVolume.hpp"
#include "render/LightBuffer.hpp"
#include "render/SceneIndirectLight.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "scenes/mesh/ViewFogResources.hpp"
#include <optional>
#include <string_view>

namespace azurerender::mesh {

struct GridVariant {
    std::array<float, 3> origin;
    float spacing;
    std::array<std::uint32_t, 3> dimensions;
    IrradianceBasis basis;
    std::vector<std::array<float, 4>> rows;
};

struct MeshLighting {
    static std::uint64_t stableSceneLightId(std::string_view);
    std::unique_ptr<ViewFogResources> fog;
    IrradianceVolume irradianceVolume;
    std::vector<GridVariant> irradianceVariants;
    std::vector<rhi::GpuBuffer> grids;
    std::unique_ptr<SceneIndirectLight> indirectLight;
    VkDeviceSize indirectLightOffset = 0;
    std::vector<std::size_t> selections;
    std::optional<std::size_t> activeIrradianceVariant;
    std::unique_ptr<IrradianceClipmapGpu> irradianceClipmap;
    bool irradianceClipmapActive = false;
    std::array<std::uint32_t, 3> irradianceClipmapDimensions{1, 1, 1};
    rhi::GpuBuffer irradianceBuffer;
    VkDeviceSize irradianceBufferBudget = 0;
    std::vector<rhi::GpuBuffer> lightBuffers;
    std::vector<rhi::GpuBuffer> clusterHeaderBuffers;
    std::vector<rhi::GpuBuffer> clusterIndexBuffers;
    LightBuffer frameLights;
    std::unique_ptr<ClusteredLightGrid> clusteredLightGrid;
    std::vector<RenderLightGpu> packedLights;
    bool clusteredLightingReported = false;
};

} // namespace azurerender::mesh
