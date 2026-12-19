#include "render/scene_passes/SceneReferenceDepthPass.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/scene_passes/ScenePipelineResources.hpp"

#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/RenderContext.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

using namespace azurerender;
namespace {
using Pass = SceneReferenceDepthPass;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Failure {};
template <class Error = Failure, class F> void reject(F operation) {
    try {
        operation();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error("Expected a failure");
}

struct Copy final : rhi::ICommandRecorder {
    unsigned depth = 0, color = 0;
    void beginRenderPass(const rhi::RenderPassBeginDesc&) override {}
    void endRenderPass() override {}
    void setViewport(float, float, float, float) override {}
    void setScissor(VkExtent2D, VkOffset2D) override {}
    void bindComputePipeline(VkPipeline) override {}
    void bindComputeDescriptorSet(VkPipelineLayout, VkDescriptorSet) override {}
    void bindPipeline(VkPipeline) override {}
    void bindDescriptorSet(VkPipelineLayout, VkDescriptorSet) override {}
    void pushConstants(VkPipelineLayout, VkShaderStageFlags, unsigned, const void*, unsigned) override {}
    void bindVertexBuffer(VkBuffer, VkDeviceSize) override {}
    void bindIndexBuffer(VkBuffer, VkDeviceSize) override {}
    void draw(unsigned) override {}
    void drawIndexed(unsigned, unsigned, unsigned, unsigned) override {}
    void drawIndexedIndirect(VkBuffer, VkDeviceSize, unsigned, unsigned) override {}
    void dispatch(unsigned, unsigned, unsigned) override {}
    void imageBarrier(const rhi::ImageBarrierDesc&) override {}
    void bufferBarrier(const rhi::BufferBarrierDesc&) override {}
    void clearColorImage(VkImage, VkImageLayout, const VkClearColorValue&) override {}
    void copyImageToBuffer(VkImage, VkBuffer, VkExtent2D) override { ++color; }
    void copyDepthImageToBuffer(VkImage, VkBuffer, VkExtent2D) override { ++depth; }
    void writeTimestamp(VkQueryPool, unsigned, VkPipelineStageFlagBits) override {}
};
struct Probe final : rhi::IRhi {
    rhi::NullRhi backend;
    Copy copy;
    unsigned fail{}, ordinal{};
    std::set<VkPipeline> pipelines;
    std::set<VkShaderModule> modules;
    std::vector<rhi::GraphicsPipelineDesc> descriptions;
    bool duplicate = false;
    std::function<void()> callback;
    void step() {
        if (++ordinal == fail) throw Failure{};
    }
    VkShaderModule createShaderModule(const std::vector<char>& code) override {
        step();
        auto v = backend.createShaderModule(code);
        modules.insert(v);
        return v;
    }
    void destroyShaderModule(VkShaderModule v) override {
        duplicate |= !modules.erase(v);
        backend.destroyShaderModule(v);
    }
    VkPipeline createGraphicsPipeline(const rhi::GraphicsPipelineDesc& d) override {
        step();
        descriptions.push_back(d);
        auto v = backend.createGraphicsPipeline(d);
        pipelines.insert(v);
        return v;
    }
    void destroyPipeline(VkPipeline v) override {
        duplicate |= !pipelines.erase(v);
        backend.destroyPipeline(v);
    }
    VkPipelineLayout createPipelineLayout(VkDescriptorSetLayout l,
                                          const rhi::PushConstantRangeDesc* r) override {
        return backend.createPipelineLayout(l, r);
    }
    void destroyPipelineLayout(VkPipelineLayout v) override { backend.destroyPipelineLayout(v); }
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& op) override { op(copy); }
    VkPipeline createComputePipeline(const rhi::ComputePipelineDesc& d) override {
        return backend.createComputePipeline(d);
    }
    void writeDescriptorBuffer(const rhi::DescriptorBufferWrite& d) override {
        backend.writeDescriptorBuffer(d);
    }
    void writeDescriptorImage(const rhi::DescriptorImageWrite& d) override {
        backend.writeDescriptorImage(d);
    }
    void writeDescriptorImageArray(const rhi::DescriptorImageArrayWrite& d) override {
        backend.writeDescriptorImageArray(d);
    }
    VkRenderPass createRenderPass(const rhi::RenderPassDesc& d) override {
        if (callback) callback();
        return backend.createRenderPass(d);
    }
    void destroyRenderPass(VkRenderPass p) override { backend.destroyRenderPass(p); }
    VkFramebuffer createFramebuffer(const rhi::FramebufferDesc& d) override {
        return backend.createFramebuffer(d);
    }
    void destroyFramebuffer(VkFramebuffer p) override { backend.destroyFramebuffer(p); }
    bool supportsFragmentStorageBuffers(VkDeviceSize bytes, std::uint32_t count) const override {
        return backend.supportsFragmentStorageBuffers(bytes, count);
    }
    VkDescriptorSetLayout
    createDescriptorSetLayout(const std::vector<rhi::DescriptorBindingDesc>& bindings) override {
        return backend.createDescriptorSetLayout(bindings);
    }
    void destroyDescriptorSetLayout(VkDescriptorSetLayout layout) override {
        backend.destroyDescriptorSetLayout(layout);
    }
    VkDescriptorPool createDescriptorPool(const rhi::DescriptorPoolDesc& desc) override {
        return backend.createDescriptorPool(desc);
    }
    void destroyDescriptorPool(VkDescriptorPool pool) override { backend.destroyDescriptorPool(pool); }
    std::vector<VkDescriptorSet> allocateDescriptorSets(VkDescriptorPool pool, VkDescriptorSetLayout layout,
                                                        unsigned count) override {
        return backend.allocateDescriptorSets(pool, layout, count);
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f, bool linear) const override {
        return backend.supportsSampledImage(f, linear);
    }
    void copyBuffer(const rhi::GpuBuffer& a, const rhi::GpuBuffer& b, VkDeviceSize s) override {
        backend.copyBuffer(a, b, s);
    }
    void transitionImageLayout(const rhi::GpuImage& a, VkImageLayout b, VkImageLayout c,
                               unsigned d) override {
        backend.transitionImageLayout(a, b, c, d);
    }
    void copyBufferToImage(const rhi::GpuBuffer& a, const rhi::GpuImage& b, unsigned w, unsigned h,
                           unsigned l, unsigned bytes) override {
        backend.copyBufferToImage(a, b, w, h, l, bytes);
    }
    void clearImage(const rhi::GpuImage& image) override { backend.clearImage(image); }
    void generateMipmaps(const rhi::GpuImage& i, VkFormat f, unsigned w, unsigned h, unsigned l) override {
        backend.generateMipmaps(i, f, w, h, l);
    }
    VkImageView createImageView(VkImage i, VkFormat f, VkImageAspectFlags a, unsigned l, unsigned b = 0,
                                VkImageViewType t = VK_IMAGE_VIEW_TYPE_2D, unsigned layers = 1) override {
        return backend.createImageView(i, f, a, l, b, t, layers);
    }
    void destroyImageView(VkImageView value) override { backend.destroyImageView(value); }
    VkSampler createSampler(const rhi::SamplerDesc& desc) override { return backend.createSampler(desc); }
    void destroySampler(VkSampler value) override { backend.destroySampler(value); }
};
void verify(const std::string& shaders) {
    for (unsigned flags = 0; flags < 8; ++flags) {
        auto request = Pass::requested({bool(flags & 1), bool(flags & 2), bool(flags & 4)}, nullptr);
        require(request.depth == bool(flags) && request.visibility == bool(flags & 6) &&
                    request.objects == bool(flags & 4),
                "program demand");
    }
    std::vector<scene::SceneInstance> instances(6);
    for (unsigned i = 0; i < instances.size(); ++i)
        instances[i].sourceIndex = i;
    instances[2].model[0] = -1;
    instances[3].model[0] = -1;
    instances[4].meshKey = 1;
    instances[5].meshKey = 1;
    instances[5].sourceIndex = 8;
    require(scene::visibleInstanceSpans(instances) == std::vector<scene::InstanceSpan>{{0, 0, 2}, {0, 2, 2}, {1, 4, 1}, {1, 8, 1}},
            "mirrored ranges");
    LoadedAsset mesh;
    mesh.materials.resize(1);
    mesh.primitives.resize(1);
    mesh.materials[0].referenceDepthStencil = Pass::Role::Protect;
    require(!Pass::usesStencil(mesh), "empty index span");
    mesh.primitives[0].indexCount = 3;
    require(Pass::usesStencil(mesh), "protect demand");
    auto ordinary = Pass::stencilState(Pass::Role::Ordinary),
         protect = Pass::stencilState(Pass::Role::Protect), respect = Pass::stencilState(Pass::Role::Respect);
    require(!ordinary.reference && protect.reference == 1 && protect.writeMask == 1 &&
                respect.compareOp == VK_COMPARE_OP_EQUAL && !respect.writeMask,
            "stencil");
    Probe probe;
    Pass pass;
    SceneMaterialSampling sampling;
    const Pass::Setup setup{{16, 16}, 2, true, shaders, {}};
    const Pass::Demand visible{true, true, false}, objects{true, true, true};
    auto& alloc = static_cast<rhi::NullGpuAllocator&>(probe.allocator());
    for (int failure = 0; failure < 8; ++failure) {
        alloc.allocationFailureAfter = failure;
        reject<std::bad_alloc>([&] { pass.initialize(probe, visible, setup); });
        require(!pass.ready() && !alloc.statistics().liveImages, "target rollback");
    }
    alloc.allocationFailureAfter = -1;
    probe.callback = [&] { reject<std::logic_error>([&] { pass.initialize(probe, visible, setup); }); };
    pass.initialize(probe, visible, setup);
    probe.callback = {};
    reject<std::logic_error>([&] { pass.initialize(probe, visible, setup); });
    require(pass.compatible(visible, {}) && !pass.compatible(objects, {}), "reuse");
    reject<std::invalid_argument>([&] { pass.stage(2, true, false); });
    reject<std::invalid_argument>([&] { pass.stage(1, true, true); });
    pass.stage(0, true, false);
    require(!pass.read(), "pending read");
    pass.submit(8);
    pass.stage(1, true, false);
    pass.abandon();
    auto capture = pass.read();
    require(capture && capture->submission == 8 && capture->packedNormals.size() == 256 &&
                capture->objectIds.size() == 256 && probe.copy.depth == 1 && probe.copy.color == 3,
            "submitted read");
    pass.submit(9);
    require(!pass.read(), "inactive frame");
    ScenePipelineResources owner;
    auto build = [&](bool indexed, bool skinned, bool culling) {
        sampling.reset();
        RenderContext context;
        context.rhi = &probe;
        context.shaderDirectory = shaders;
        context.bindlessTextures = indexed;
        SceneMaterialSampling::Setup config{};
        config.referenceCamera = true;
        config.frameCount = 2;
        config.bindless = indexed;
        sampling.prepare(context, config, {&mesh});
        probe.descriptions.clear();
        probe.ordinal = 0;
        owner.build(probe, [&](ScenePipelineResources::View& pending) {
            pending.layout = probe.createPipelineLayout(VK_NULL_HANDLE, nullptr);
            const Pass::Programs programs{shaders, indexed, skinned, culling};
            const MaterialUvGradientSupport quad{VK_SHADER_STAGE_FRAGMENT_BIT, VK_SUBGROUP_FEATURE_QUAD_BIT};
            rhi::GraphicsPipelineDesc desc{};
            desc.layout = pending.layout;
            pass.populateDepth(pending.depth, desc, programs, sampling, quad, false);
            pass.populateDepth(pending.depth, desc, programs, sampling, quad, true);
            pass.populateOutline(pending.depth, desc, programs);
        });
    };
    for (unsigned failure = 1; failure <= 27; ++failure) {
        probe.fail = failure;
        reject([&] { build(false, false, true); });
        require(probe.modules.empty() && probe.pipelines.empty() && !probe.duplicate, "pending group leaked");
    }
    probe.fail = 0;
    for (bool indexed : {false, true})
        for (bool skinned : {false, true})
            for (bool culling : {false, true}) {
                build(indexed, skinned, culling);
                const auto& d = probe.descriptions;
                require(d.size() == 22 && probe.modules.empty() && d[0].frontFace != d[1].frontFace &&
                            d[2].cullMode == static_cast<VkCullModeFlags>(VK_CULL_MODE_NONE),
                        "orientations");
                require(d[0].cullMode == static_cast<VkCullModeFlags>(culling ? VK_CULL_MODE_BACK_BIT
                                                                              : VK_CULL_MODE_NONE) &&
                            d[18].cullMode == static_cast<VkCullModeFlags>(culling ? VK_CULL_MODE_FRONT_BIT
                                                                                   : VK_CULL_MODE_NONE),
                        "culling");
                require(d[0].depthWrite && d[0].depthCompare == VK_COMPARE_OP_GREATER &&
                            !d[0].colorWriteMasks[1] && d[9].colorWriteMasks[1] == 15 &&
                            d[9].colorWriteMasks[2] == 1 && !d[18].colorWriteMasks[2],
                        "outputs");
                owner.reset();
                require(probe.pipelines.empty() && !probe.duplicate, "release");
            }
    sampling.reset();
    pass.reset();
    pass.reset();
    const std::string invalid;
    reject<std::exception>([&] { pass.initialize(probe, objects, {{16, 16}, 2, true, invalid, {}}); });
    require(!pass.ready() && !alloc.statistics().liveImages, "visibility rollback");
    pass.initialize(probe, objects, setup);
    require(pass.objectView(1) && pass.compatible(objects, {}), "visibility output");
    ReferenceCameraView view;
    view.extent = {16, 16};
    view.produceSceneDepth = true;
    view.produceSceneVisibilityInputs = true;
    view.objectVisibility.emplace();
    std::optional<PreparedReferenceCameraView> camera(std::in_place, view);
    require(Pass::active(camera).objects && !Pass::active({}).depth, "camera demand");
    SceneInstanceSnapshot snapshot;
    rhi::NullCommandRecorder commands;
    pass.recordObjects(commands, 1, snapshot, *camera, VK_NULL_HANDLE);
    require(!commands.calls.empty(), "neutral visibility");
    pass.stage(1, true, true);
    pass.submit(42);
    capture = pass.read();
    require(capture && capture->submission == 42 && capture->objectVisibility.size() == 256, "object read");
    pass.reset();
    require(!pass.read() && !alloc.statistics().liveImages && !alloc.statistics().liveBuffers &&
                !probe.duplicate && probe.pipelines.empty() && probe.modules.empty(),
            "unload");
}
} // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "Expected shaders");
    verify(argv[1]);
    std::cout << "8 attachment interruptions, 27 pipeline and shader interruptions, 8 mode combinations, "
                 "reentry, visibility and readback passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
