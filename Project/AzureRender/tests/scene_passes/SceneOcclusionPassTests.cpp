#include "render/scene_passes/SceneOcclusionPass.hpp"
#include <functional>
#include <type_traits>
#include "render/DepthPrepassSplit.hpp"
#include "rhi/NullRhi.hpp"
#include "rhi/RenderPassDescription.hpp"
#include <iostream>
#include <algorithm>
#include <array>
#include <cstring>
using namespace azurerender;
namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template <class F> void rejects(F action) {
    bool failed = false;
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    require(failed, "Expected rejection");
}
rhi::RenderPassDesc description() {
    rhi::RenderPassDesc result;
    result.depthAttachment = 1;
    result.attachments = {{VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
                          {VK_FORMAT_D32_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, true, true, true},
                          {VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false}};
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    result.dependencies.push_back(dependency);
    return result;
}
} // namespace

namespace {
using Pass = SceneOcclusionPass;
static_assert(!std::is_copy_constructible_v<Pass> && !std::is_move_constructible_v<Pass>);
struct Interrupt final : rhi::ICommandRecorder {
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
    std::function<void()> nested;
    void imageBarrier(const rhi::ImageBarrierDesc&) override {
        nested();
        throw std::runtime_error("interrupted");
    }
    void bufferBarrier(const rhi::BufferBarrierDesc&) override {}
    void clearColorImage(VkImage, VkImageLayout, const VkClearColorValue&) override {}
    void copyImageToBuffer(VkImage, VkBuffer, VkExtent2D) override { ++color; }
    void copyDepthImageToBuffer(VkImage, VkBuffer, VkExtent2D) override { ++depth; }
    void writeTimestamp(VkQueryPool, unsigned, VkPipelineStageFlagBits) override {}
};

template <class T> T handle(std::uintptr_t value) { return reinterpret_cast<T>(value); }
void verify(const std::string& shaders) {
    rhi::NullRhi backend;
    auto& allocator = static_cast<rhi::NullGpuAllocator&>(backend.allocator());
    auto desc = std::make_shared<rhi::RenderPassDesc>(description());
    Pass::Setup setup{2, {16, 16}, desc, VK_FORMAT_D32_SFLOAT, true, true, true, VK_SAMPLE_COUNT_1_BIT};
    Pass::Attachments targets{desc.get(),
                              handle<VkFramebuffer>(11),
                              handle<VkImage>(12),
                              handle<VkImageView>(13),
                              {handle<VkImage>(14), handle<VkImage>(15), {}},
                              {16, 16},
                              VK_SAMPLE_COUNT_1_BIT,
                              true,
                              false};
    LoadedAsset mesh;
    auto& material = mesh.materials.emplace_back();
    mesh.vertices.resize(1);
    mesh.primitives.resize(1);
    mesh.primitives[0].indexCount = 3;
    mesh.primitives[0].nodeIndex = 0;
    auto bind = std::make_shared<AssetPose>();
    bind->jointMatrices.push_back(scene::identityMatrix());
    bind->nodeWorldOpacities = {1};
    std::vector<std::shared_ptr<const AssetPose>> poses{bind};
    std::vector<scene::SceneInstance> instances;
    std::vector<const scene::SceneInstance*> visible;
    std::vector<Pass::Span> spans;
    std::vector<std::array<float, 16>> clip;
    auto resize = [&](unsigned count) {
        instances.resize(count);
        visible.clear();
        clip.assign(count, scene::identityMatrix());
        for (unsigned i = 0; i < count; ++i) {
            instances[i].sourceIndex = i;
            visible.push_back(&instances[i]);
        }
        spans = scene::visibleInstanceSpans(instances);
    };
    Pass pass;
    bool nested = false, animated = false, morphed = false;
    auto meshAt = [&](std::size_t key) -> const LoadedAsset& {
        require(!key, "mesh key");
        if (nested) {
            nested = false;
            rejects([&] { pass.bind(0); });
            rejects([&] { pass.configure(backend, allocator, setup); });
        }
        return mesh;
    };
    AssetPose animatedPose = *bind;
    auto poseAt = [&](std::size_t index) {
        return Pass::Pose{animated && index == 0 ? animatedPose : *bind,
                          {morphed && index == 0 ? 1.F : 0.F, 0.F}};
    };
    Pass::Candidates input{instances,
                           visible,
                           spans,
                           poses,
                           clip,
                           1,
                           Pass::Lookup<const LoadedAsset&>(meshAt),
                           Pass::Lookup<Pass::Pose>(poseAt),
                           true};
    auto prepare = [&](unsigned slot = 0) { pass.prepare(slot, true, shaders, input); };
    auto noPass = [&] {
        rejects([&] { pass.depthPass({}); });
        rejects([&] { pass.colorPass(); });
        require(!pass.output(0).buffer && !pass.recorded(0), "disabled pass");
    };
    auto clean = [&] {
        pass.reset();
        pass.reset();
        noPass();
        require(!allocator.statistics().liveBuffers && !allocator.statistics().liveImages,
                "occlusion allocations survived reset");
    };
    auto idle = [&] {
        prepare();
        require(!pass.prepared(0) && !pass.output(0).buffer && !pass.active(0, targets),
                "unexpected candidate");
    };
    noPass();
    rejects([&] { prepare(); });
    pass.configure(backend, allocator, setup);
    rejects([&] { pass.configure(backend, allocator, setup); });
    resize(0);
    idle();
    noPass();
    resize(255);
    idle();
    resize(256);
    visible.pop_back();
    idle();
    resize(257);
    animated = true;
    idle();
    animated = false;
    morphed = true;
    idle();
    morphed = false;
    bind->nodeWorldOpacities[0] = .99F;
    idle();
    bind->nodeWorldOpacities[0] = 1;
    material.nprDiffuse.rimOrigin.present = true;
    idle();
    material.nprDiffuse.rimOrigin.present = false;
    material.showcasePlatform = 1;
    input.platform = false;
    idle();
    input.platform = true;
    material.showcasePlatform = 0;
    spans[0].instanceCount = 258;
    rejects([&] { prepare(); });
    spans[0].instanceCount = 0;
    rejects([&] { prepare(); });
    noPass();
    clean();
    resize(256);
    for (unsigned mode = 0; mode < 5; ++mode) {
        auto policy = setup;
        if (mode == 0) policy.samples = VK_SAMPLE_COUNT_4_BIT;
        if (mode == 1) policy.culling = false;
        if (mode == 2) policy.extent = {8192, 8192};
        if (mode == 3) desc->attachments[1].clearStencil = true;
        if (mode == 4) policy.description.reset();
        pass.configure(backend, allocator, policy);
        idle();
        noPass();
        clean();
        desc->attachments[1].clearStencil = false;
    }
    mesh.hasSkin = true;
    pass.configure(backend, allocator, setup);
    idle();
    clean();
    mesh.hasSkin = false;
    bind->jointMatrices[0][0] = 2;
    pass.configure(backend, allocator, setup);
    idle();
    clean();
    bind->jointMatrices[0][0] = 1;
    mesh.vertices[0].weights[0] = .5F;
    pass.configure(backend, allocator, setup);
    idle();
    clean();
    mesh.vertices[0].weights[0] = 1;
    for (int at = 0; at < 11; ++at) {
        pass.configure(backend, allocator, setup);
        allocator.allocationFailureAfter = at;
        prepare();
        allocator.allocationFailureAfter = -1;
        require(!pass.prepared(0) && !pass.fallback().empty() && !pass.recorded(0), "failure published");
        prepare();
        require(!pass.output(0).buffer, "failure not latched");
        prepare(1);
        require(pass.output(1).count == 256, "slot failure leaked");
        clean();
    }
    pass.configure(backend, allocator, setup);
    resize(257);
    spans = {{0, 0, 1}, {0, 1, 256}};
    morphed = true;
    nested = true;
    prepare();
    require(!nested && pass.prepared(0) && pass.output(0).capacity == 256 && pass.output(0).count == 256,
            "compaction");
    require(pass.active(0, targets) && pass.depthPass({}).renderPass != pass.colorPass(),
            "compatible depth pass");
    auto wrong = targets;
    wrong.colors[1] = VK_NULL_HANDLE;
    require(!pass.active(0, wrong), "missing color");
    wrong = targets;
    wrong.extent.width++;
    require(!pass.active(0, wrong), "extent mismatch");
    wrong = targets;
    wrong.singlePass = true;
    require(!pass.active(0, wrong), "single pass");
    auto mapping = pass.takeMapping(0);
    require(mapping.offsets.size() == 257 && mapping.slots.front() == UINT32_MAX && mapping.slots[1] == 0 &&
                mapping.slots.back() == 255,
            "stable mapping");
    rejects([&] { pass.takeMapping(0); });
    const auto first = pass.bind(0);
    rejects([&] { pass.bind(0); });
    VkDrawIndexedIndirectCommand command{};
    std::memcpy(&command, pass.source(first).mapped, sizeof(command));
    require(command.firstInstance == 1 && command.indexCount == 3 && command.instanceCount == 1,
            "indirect command");
    prepare(1);
    const auto other = pass.bind(1);
    require(pass.output(1).buffer->buffer != pass.output(0).buffer->buffer, "slot alias");
    prepare();
    rejects([&] { pass.source(first); });
    require(pass.source(other).buffer != VK_NULL_HANDLE, "foreign slot invalidated");
    Pass foreign;
    foreign.configure(backend, allocator, setup);
    foreign.prepare(0, true, shaders, input);
    const auto alien = foreign.bind(0);
    rejects([&] { pass.source(alien); });
    rejects([&] { foreign.source(first); });
    foreign.reset();
    const auto interrupted = pass.bind(0);
    Interrupt recorder;
    bool attempted = false;
    recorder.nested = [&] {
        attempted = true;
        rejects([&] { prepare(); });
    };
    rejects([&] { pass.recordAfterDepth(recorder, interrupted, targets); });
    require(attempted && !pass.recorded(0), "failed recording published");
    rhi::NullCommandRecorder commands;
    morphed = false;
    prepare();
    const auto grown = pass.bind(0);
    rejects([&] { pass.source(interrupted); });
    require(pass.output(0).capacity == 512 && pass.output(0).count == 257, "growth");
    rejects([&] { pass.cull(commands, grown); });
    pass.hierarchy(commands, grown, targets.view);
    pass.cull(commands, grown);
    rejects([&] { pass.cull(commands, grown); });
    require(!pass.recorded(0), "early completion");
    pass.resume(commands, grown, targets.depth, targets.colors);
    require(pass.recorded(0), "graph recording");
    rejects([&] { pass.resume(commands, grown, targets.depth, targets.colors); });
    pass.recordAfterDepth(commands, other, targets);
    require(pass.recorded(1), "direct recording");
    rejects([&] { pass.recordAfterDepth(commands, other, targets); });
    pass.prepare(1, false, shaders, input);
    rejects([&] { pass.source(other); });
    require(!pass.recorded(1) && !pass.prepared(1), "disabled slot");
    clean();
    rejects([&] { pass.source(grown); });
    pass.configure(backend, allocator, setup);
    prepare();
    const auto rebuilt = pass.bind(0);
    rejects([&] { pass.source(grown); });
    pass.recordAfterDepth(commands, rebuilt, targets);
    require(pass.recorded(0), "rebuild recording");
    clean();
}
} // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "Expected shader directory");
    verify(argv[1]);
    std::cout << "11 allocation interruptions, depth split, conservative mapping, cross-owner and stale "
                 "tickets, reuse, reentry, recovery passed"
              << std::endl;
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
