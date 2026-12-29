#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "scenes/mesh/MaterialFallbacks.hpp"
#include "scenes/mesh/MeshUniformBuffers.hpp"
#include "render/EnvironmentAsset.hpp"
#include "render/sky/SkyMaterialGpu.hpp"
#include "render/EnvironmentCubeTexture.hpp"
#include "render/OctahedralEnvironmentGpu.hpp"
#include "render/scene_passes/SceneDescriptorBindings.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/ScenePipelineResources.hpp"

namespace azurerender::mesh {

struct MeshMaterialResources {
    MaterialFallbacks fallbacks;
    SceneDescriptorBindings descriptors;
    ScenePipelineResources graphics;
    SceneMaterialSampling sampling;
    // Global texture array path, enabled when the device offers descriptor
    // indexing. False keeps the per-material fixed descriptor tables.
    bool bindlessTextures = false;
    std::uint32_t indexedMaterialReserve = 0;
    bool computeSkinningEnabled = false;
    std::string shaderDirectory;
    std::string rampAtlasPath;
    SceneEnvironmentSource environmentSource;
    GpuTexture environmentTexture;
    std::unique_ptr<EnvironmentCubeTexture> environmentCube;
    std::unique_ptr<OctahedralEnvironmentGpu> probeFieldTexture;
    rhi::GpuBuffer probeFieldBuffer;
    bool probeFieldActive = false;
    GpuTexture toonRampTexture;
    VkImageView environmentBaseMipView = VK_NULL_HANDLE;
    std::vector<VkImageView> environmentPrefilterViews;
    VkDescriptorSetLayout iblPrefilterSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool iblPrefilterPool = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> iblPrefilterSets;
    VkPipelineLayout iblPrefilterPipelineLayout = VK_NULL_HANDLE;
    VkPipeline iblPrefilterPipeline = VK_NULL_HANDLE;
    MeshUniformBuffers uniforms;
    std::unique_ptr<SkyMaterialGpu> sky;

    SceneSetLayouts layouts() const { return uniforms.layouts(descriptors.layout()); }
    void bind(rhi::ICommandRecorder& commands, std::size_t slot, std::size_t material = 0) const {
        uniforms.sets(slot).bind(commands, graphics.view().layout, descriptors.at(slot, material));
    }
    // Immutable material table. Owned from load through retirement at unload.
    rhi::GpuBuffer materialSurfaceProfiles;
};

} // namespace azurerender::mesh
