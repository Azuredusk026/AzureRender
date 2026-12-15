#include "render/scene_passes/SceneSurfaceOverlays.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "rhi/NullRhi.hpp"

#include <iostream>
#include <stdexcept>
#include <type_traits>

using namespace azurerender;
namespace {
using Overlays = SceneSurfaceOverlays;
using Target = Overlays::Target;
static_assert(!std::is_copy_constructible_v<Overlays> && !std::is_move_assignable_v<Overlays>);

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class PipelineProbe final : public rhi::IRhi {
public:
    rhi::NullRhi backend;
    std::vector<rhi::GraphicsPipelineDesc> descriptions;
    std::vector<VkPipeline> created, destroyed;
    std::size_t failAt = 99;
    bool returnNull = false;

    VkPipeline createGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc) override {
        if (created.size() == failAt) {
            if (returnNull) return VK_NULL_HANDLE;
            throw std::bad_alloc();
        }
        descriptions.push_back(desc);
        created.push_back(backend.createGraphicsPipeline(desc));
        return created.back();
    }
    void destroyPipeline(VkPipeline handle) override {
        destroyed.push_back(handle);
        backend.destroyPipeline(handle);
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f,bool linear)const override {return backend.supportsSampledImage(f,linear);}
    void copyBuffer(const rhi::GpuBuffer& a,const rhi::GpuBuffer& b,VkDeviceSize s)override {backend.copyBuffer(a,b,s);}
    void transitionImageLayout(const rhi::GpuImage& a,VkImageLayout b,VkImageLayout c,unsigned d)override {backend.transitionImageLayout(a,b,c,d);}
    void copyBufferToImage(const rhi::GpuBuffer& a,const rhi::GpuImage& b,unsigned w,unsigned h,unsigned l,unsigned bytes)override {backend.copyBufferToImage(a,b,w,h,l,bytes);}
    void clearImage(const rhi::GpuImage& image)override {backend.clearImage(image);}
    void generateMipmaps(const rhi::GpuImage& i,VkFormat f,unsigned w,unsigned h,unsigned l)override {backend.generateMipmaps(i,f,w,h,l);}
    VkImageView createImageView(VkImage i,VkFormat f,VkImageAspectFlags a,unsigned l,unsigned b=0,VkImageViewType t=VK_IMAGE_VIEW_TYPE_2D,unsigned layers=1)override {return backend.createImageView(i,f,a,l,b,t,layers);}
    void destroyImageView(VkImageView value)override {backend.destroyImageView(value);}
    VkSampler createSampler(const rhi::SamplerDesc& desc)override {return backend.createSampler(desc);}
    void destroySampler(VkSampler value)override {backend.destroySampler(value);}
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& record)override {backend.executeOneShot(record);}
#define UNUSED_RHI_RESULT(type,name,args) type name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
#define UNUSED_RHI_VOID(name,args) void name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
    UNUSED_RHI_RESULT(VkShaderModule,createShaderModule,(const std::vector<char>&))
    UNUSED_RHI_VOID(destroyShaderModule,(VkShaderModule))
    UNUSED_RHI_RESULT(VkPipelineLayout,createPipelineLayout,(VkDescriptorSetLayout,const rhi::PushConstantRangeDesc*))
    UNUSED_RHI_VOID(destroyPipelineLayout,(VkPipelineLayout))
    UNUSED_RHI_RESULT(VkPipeline,createComputePipeline,(const rhi::ComputePipelineDesc&))
    UNUSED_RHI_RESULT(VkDescriptorSetLayout,createDescriptorSetLayout,(const std::vector<rhi::DescriptorBindingDesc>&))
    UNUSED_RHI_VOID(destroyDescriptorSetLayout,(VkDescriptorSetLayout))
    UNUSED_RHI_RESULT(VkDescriptorPool,createDescriptorPool,(const rhi::DescriptorPoolDesc&))
    UNUSED_RHI_VOID(destroyDescriptorPool,(VkDescriptorPool))
    UNUSED_RHI_RESULT(std::vector<VkDescriptorSet>,allocateDescriptorSets,(VkDescriptorPool,VkDescriptorSetLayout,unsigned))
    UNUSED_RHI_VOID(writeDescriptorImage,(const rhi::DescriptorImageWrite&))
    UNUSED_RHI_VOID(writeDescriptorImageArray,(const rhi::DescriptorImageArrayWrite&))
    UNUSED_RHI_VOID(writeDescriptorBuffer,(const rhi::DescriptorBufferWrite&))
    UNUSED_RHI_RESULT(VkRenderPass,createRenderPass,(const rhi::RenderPassDesc&))
    UNUSED_RHI_VOID(destroyRenderPass,(VkRenderPass))
    UNUSED_RHI_RESULT(VkFramebuffer,createFramebuffer,(const rhi::FramebufferDesc&))
    UNUSED_RHI_VOID(destroyFramebuffer,(VkFramebuffer))
#undef UNUSED_RHI_RESULT
#undef UNUSED_RHI_VOID
};

rhi::GraphicsPipelineDesc description(unsigned attachments) {
    rhi::GraphicsPipelineDesc desc;
    desc.vertexBindings = {{0, 32}, {1, 16}};
    desc.colorAttachmentCount = attachments;
    desc.colorWriteMasks.assign(attachments, 15);
    desc.depthCompare = VK_COMPARE_OP_LESS;
    return desc;
}

void variants(bool cull) {
    PipelineProbe probe;
    auto color = description(1);
    auto snapshot = description(6);
    color.cullMode = cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    snapshot.cullMode = cull ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
    snapshot.depthTest = false;
    {
        Overlays overlays;
        overlays.initialize(probe, {{true, true}}, color, snapshot);
        require(overlays.enabled() && probe.created.size() == 16, "Missing variants");
        for (unsigned i = 0; i < 16; ++i) {
            const auto& desc = probe.descriptions[i];
            const auto target = i < 8 ? Target::Color : Target::Snapshot;
            const bool colored = (i & 4) != 0;
            const bool both = (i & 2) != 0;
            const bool mirrored = (i & 1) != 0;
            require(overlays.pipeline(target, colored, both, mirrored) == probe.created[i], "Variant lookup");
            require(desc.cullMode == VkCullModeFlags(both || !cull ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT), "Cull policy");
            require(desc.frontFace == (mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE), "Facing");
            require(desc.vertexBindings[0].stride == 32 && desc.vertexBindings[1].stride == (colored ? 16U : 0U),
                    "Vertex color fallback");
            require(desc.depthTest == (i < 8) && !desc.depthWrite && desc.depthCompare == VK_COMPARE_OP_LESS_OR_EQUAL,
                    "Depth ownership");
            require(desc.alphaBlend && desc.primaryColorBlend == rhi::PrimaryColorBlend::Additive, "Overlay blending");
            std::vector<VkColorComponentFlags> masks(i < 8 ? 1 : 6, 0);
            masks[0] = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
            require(desc.colorWriteMasks == masks && desc.colorAttachmentCount == masks.size(), "Attachment masks");
        }
        require(color.depthWrite && snapshot.colorWriteMasks.back() == 15 && !color.alphaBlend, "Input mutation");
        overlays.initialize(probe, {{false, true}}, color, snapshot);
        require(probe.destroyed.size() == 16 && probe.created.size() == 24 &&
                !overlays.pipeline(Target::Color, false, false, false), "Selective rebuild");
    }
    require(probe.created == probe.destroyed, "Destructor ownership");
}

void failures() {
    for (const bool nullHandle : {false, true}) for (unsigned i = 0; i < 16; ++i) {
        PipelineProbe probe;
        Overlays overlays;
        probe.failAt = i;
        probe.returnNull = nullHandle;
        bool caught = false;
        try { overlays.initialize(probe, {{true, true}}, description(1), description(3)); }
        catch (const std::bad_alloc&) { caught = !nullHandle; }
        catch (const std::runtime_error&) { caught = nullHandle; }
        require(caught && !overlays.enabled() && probe.created.size() == i && probe.created == probe.destroyed,
                "Partial creation cleanup");
        probe.failAt = 99;
        overlays.initialize(probe, {{true, false}}, description(1), description(3));
        require(overlays.enabled() && probe.created.size() == i + 8, "Retry after rollback");
        overlays.reset();
        overlays.reset();
        require(!overlays.enabled() && probe.created == probe.destroyed, "Repeated teardown");
    }
}

void recording() {
    LoadedAsset plain, mesh;
    plain.materials.resize(1);
    mesh.materials.resize(3);
    mesh.primitives.resize(3);
    for (unsigned i = 0; i < 3; ++i) {
        auto& layers = mesh.materials[i].unlitTextureLayers;
        layers.present = true;
        layers.useVertexColor = true;
        layers.submission = i == 1 ? UnlitTextureLayers::Submission::ProjectedHistory
                                   : UnlitTextureLayers::Submission::OpaqueOverlay;
        mesh.primitives[i].materialIndex = i;
    }
    mesh.materials[2].nprDiffuse.screenLightingNormal = true;
    Overlays::Demand demand;
    demand.include(plain);
    PipelineProbe probe;
    Overlays overlays;
    overlays.initialize(probe, demand, {}, {});
    require(!overlays.enabled() && probe.created.empty(), "Unexpected demand");
    demand.include(mesh);
    require(demand.streams[0] && !demand.streams[1], "Missing vertex stream fallback");
    mesh.vertexColors.resize(3);
    demand.include(mesh);
    require(demand.streams[0] && demand.streams[1], "Union of mesh demands");
    RecordingBufferSet buffers;
    buffers.vertices.resize(2);
    buffers.indices.resize(2);
    const std::vector<std::array<std::uint32_t, 3>> spans{{0, 0, 1}, {1, 5, 2}, {1, 9, 1}};
    for (const auto target : {Target::Color, Target::Snapshot}) {
        rhi::NullCommandRecorder commands;
        std::vector<std::array<std::uint32_t, 3>> draws;
        unsigned lookups = 0;
        const auto record = [&] {
            overlays.record(target, commands, buffers, spans,
                [&](std::uint32_t key) -> Overlays::MeshView {
                    ++lookups;
                    return {key ? mesh : plain, key * 4, key * 8};
                },
                [&](const Overlays::MeshView& view, const AssetPrimitive& p, std::uint32_t first, std::uint32_t count) {
                    require(&view.asset == &mesh && view.textureBase == 4 && view.materialBase == 8, "Mesh identity");
                    draws.push_back({p.materialIndex, first, count});
                });
        };
        record();
        require(!lookups && commands.calls.empty() && draws.empty(), "Disabled path");
        overlays.initialize(probe, demand, description(1), description(3));
        record();
        require(lookups == 3 && commands.calls.size() == 4, "Visible span binding");
        for (unsigned i = 0; i < 4; ++i)
            require(commands.calls[i].name == (i % 2 ? "bindIndexBuffer" : "bindVertexBuffer"), "Binding order");
        const std::vector<std::array<std::uint32_t, 3>> color{{0,5,2}, {2,5,2}, {0,9,1}, {2,9,1}};
        const std::vector<std::array<std::uint32_t, 3>> snapshot{{0,5,2}, {0,9,1}};
        require(draws == (target == Target::Color ? color : snapshot), "Overlay filtering and instance ranges");
        overlays.reset();
    }
}
} // namespace

int main() {
    try {
        recording();
        variants(true);
        variants(false);
        failures();
        std::cout << "Surface overlays: recording, variants, 32 creation failures and teardown passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
