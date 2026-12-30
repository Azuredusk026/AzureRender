#pragma once
#include "render/scene_passes/SceneFrameSets.hpp"

#include "render/PlanarReflectionView.hpp"
#include "render/scene_passes/SceneDescriptorBindings.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include <memory>
#include <string>

namespace azurerender {
struct SceneInstanceSnapshot;

// Frame-local color and depth, one immutable list of reflected draws per
// recording. Geometry, joint buffers and base textures belong to the scene.
class PlanarReflectionGpu final {
public:
    struct Push {
        internal::Matrix4 model;
        std::array<std::uint32_t,4> indices{};
        std::array<float,4> controls{};
        std::array<float,4> coverage{};
    };
    static_assert(sizeof(Push)==112);
    struct Draw {
        VkBuffer vertices,indices,colors;
        VkDescriptorSet set;
        SceneFrameSets frame;
        std::uint32_t count,first;
        Push push;
    };
    using Draws=std::vector<Draw>;
    struct Inputs {
        const SceneMeshStore& meshes;
        const SceneMaterialTable& materials;
        const SceneDescriptorBindings& descriptors;
        const SceneInstanceSnapshot& snapshot;
        std::size_t slot;
        SceneFrameSets frame;
        std::uint32_t instance=0;
        bool radiance=true;
    };

    PlanarReflectionGpu(rhi::IRhi& backend,std::size_t frames,VkExtent2D extent,VkFormat depth,
                        const scene::PlanarReflector& plane);
    ~PlanarReflectionGpu() { release(); }
    PlanarReflectionGpu(const PlanarReflectionGpu&)=delete;
    PlanarReflectionGpu& operator=(const PlanarReflectionGpu&)=delete;
    void initialize(const std::string& shaders,const SceneSetLayouts&,bool bindless,bool colored = false);
    void append(Draws&,const Inputs&,const LoadedAsset& mesh,std::size_t key,const internal::Matrix4& model,
                std::uint32_t jointBase,const std::array<float,2>& morph) const;
    void record(rhi::ICommandRecorder&,const Draws&) const;
    VkImageView view(std::size_t slot) const { return frames_.at(slot).colorView; }
    VkExtent2D extent() const { return extent_; }
    rhi::RenderPassBeginDesc begin(std::size_t slot) const;
private:
    struct Frame {
        rhi::GpuImage color{},depth{};
        VkImageView colorView{},depthView{};
        VkFramebuffer framebuffer{};
    };
    rhi::IRhi& rhi_;
    VkExtent2D extent_{};
    VkRenderPass pass_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    VkPipeline colorPipeline_{};
    std::vector<Frame> frames_;
    void release() noexcept;
};
} // namespace azurerender
