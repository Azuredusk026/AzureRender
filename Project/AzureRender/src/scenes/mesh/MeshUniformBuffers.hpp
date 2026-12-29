#pragma once

#include "render/scene_passes/SceneFrameSets.hpp"
#include "scenes/mesh/MeshShaderData.hpp"
#include "render/ReferenceObjectRasterUniforms.hpp"
#include "scenes/mesh/MeshProgramTypes.hpp"

namespace azurerender::mesh {

class MeshUniformBuffers final {
public:
    MeshUniformBuffers() = default;
    ~MeshUniformBuffers() { reset(); }
    MeshUniformBuffers(const MeshUniformBuffers&) = delete;
    MeshUniformBuffers& operator=(const MeshUniformBuffers&) = delete;

    static constexpr unsigned viewBindings = 2;
    static constexpr unsigned featureBindings = 8;
    static constexpr unsigned bindingCount = viewBindings + featureBindings;
    static constexpr unsigned fragmentCount = bindingCount - 1;
    static constexpr unsigned vertexCount = bindingCount - 1;

    void create(rhi::IRhi&, rhi::IGpuAllocator&, bool referenceObjects);
    void reset() noexcept;
    SceneSetLayouts layouts(VkDescriptorSetLayout material) const { return {view_, material, features_}; }
    SceneFrameSets sets(std::size_t slot) const { return slots_.at(slot).sets; }
    void upload(std::size_t slot, const FrameUniformValues&, float seconds);
    void uploadObjectPages(std::size_t slot, const SceneReferenceObjectShadowRasterArray&);

private:
    struct Slot {
        SceneFrameSets sets;
        std::array<rhi::GpuBuffer, bindingCount> buffers{};
        // CPU mirrors are local to the completed frame slot. Reading a
        // host-visible GPU mapping here may be prohibitively expensive.
        FrameUniformValues previous{};
        SceneReferenceObjectShadowRasterArray previousPages{};
        bool uploaded{}, pagesUploaded{};
    };
    rhi::IRhi* backend_{};
    rhi::IGpuAllocator* allocator_{};
    VkDescriptorSetLayout view_{}, features_{};
    VkDescriptorPool pool_{};
    std::array<Slot, kMaxFramesInFlight> slots_{};
    bool referenceObjects_{};
};
} // namespace azurerender::mesh
