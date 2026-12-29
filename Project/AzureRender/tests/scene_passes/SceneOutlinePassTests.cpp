#include "render/scene_passes/SceneOutlinePass.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/RenderContext.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>

using namespace azurerender;
namespace {
using Pass = SceneOutlinePass;
using Target = Pass::Target;
void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}
template <class Handle> Handle handle(std::uintptr_t n) { return reinterpret_cast<Handle>(n); }
struct Interrupted {};
struct Commands final : rhi::ICommandRecorder {
    struct Draw {
        unsigned count, first, tile;
        float opacity;
    };
    std::array<unsigned char, 208> bytes{};
    std::vector<Draw> draws;
    std::vector<VkPipeline> pipelines;
    std::vector<VkDescriptorSet> sets;
    std::function<void()> nested;
    unsigned calls = 0, fail = 0;
    void step() {
        if (++calls == fail) throw Interrupted{};
    }
    template <class T> T read(unsigned offset) const {
        T v{};
        std::memcpy(&v, bytes.data() + offset, sizeof(T));
        return v;
    }
    void bindPipeline(VkPipeline p) override {
        step();
        pipelines.push_back(p);
        if (nested) nested();
    }
    void bindGraphicsDescriptorSets(VkPipelineLayout pipelineLayout, const VkDescriptorSet* table,
                                    std::uint32_t count) override {
        if (count != 3 || !table || !table[0] || !table[1] || !table[2] || table[0] == table[1] ||
            table[0] == table[2] || table[1] == table[2])
            throw std::logic_error("Missing frame, material or feature descriptors");
        bindDescriptorSet(pipelineLayout, table[1]);
    }
    void bindDescriptorSet(VkPipelineLayout l, VkDescriptorSet set) override {
        step();
        require(l == handle<VkPipelineLayout>(1), "layout");
        sets.push_back(set);
    }
    void bindVertexBuffer(VkBuffer, VkDeviceSize) override { step(); }
    void bindIndexBuffer(VkBuffer, VkDeviceSize) override { step(); }
    void pushConstants(VkPipelineLayout l, VkShaderStageFlags stages, unsigned offset, const void* value,
                       unsigned size) override {
        step();
        require(l == handle<VkPipelineLayout>(1) &&
                    stages == (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT) &&
                    offset + size <= bytes.size(),
                "push range");
        std::memcpy(bytes.data() + offset, value, size);
    }
    void drawIndexed(unsigned n, unsigned first, unsigned count, unsigned source) override {
        step();
        require(n == 6 && first == 12, "indices");
        draws.push_back({count, source, read<unsigned>(136), read<float>(140)});
    }
    void beginRenderPass(const rhi::RenderPassBeginDesc&) override {
        throw std::logic_error("unexpected render pass");
    }
    void endRenderPass() override {}
    void setViewport(float, float, float, float) override {}
    void setScissor(VkExtent2D, VkOffset2D) override {}
    void bindComputePipeline(VkPipeline) override {}
    void bindComputeDescriptorSet(VkPipelineLayout, VkDescriptorSet) override {}
    void draw(unsigned) override {}
    void drawIndexedIndirect(VkBuffer, VkDeviceSize, unsigned, unsigned) override {}
    void dispatch(unsigned, unsigned, unsigned) override {}
    void imageBarrier(const rhi::ImageBarrierDesc&) override {}
    void bufferBarrier(const rhi::BufferBarrierDesc&) override {}
    void clearColorImage(VkImage, VkImageLayout, const VkClearColorValue&) override {}
    void copyImageToBuffer(VkImage, VkBuffer, VkExtent2D) override {}
    void writeTimestamp(VkQueryPool, unsigned, VkPipelineStageFlagBits) override {}
};
SceneInstanceSnapshot snapshot(bool active = false, bool mirror = true) {
    SceneInstanceSnapshot result;
    result.buffers.vertices.resize(2);
    result.buffers.indices.resize(2);
    result.buffers.outlineMaskTiles = {9, UINT32_MAX, UINT32_MAX, 3, 4};
    result.gizmo.active = true;
    result.gizmo.selectedPrimitive = 0;
    result.gizmo.scale[0] = mirror ? -1.F : 1.F;
    result.settings.antiAliasing = 2;
    result.settings.sceneLightingEnabled = true;
    result.instances.resize(5);
    result.visibleSpans = {{0, 0, 1}, {1, 0, 5}};
    result.frameIndex = 1;
    result.nodeWorldOpacities = {{0}, {1}, {1}, {.5F}, {.5F}};
    result.singlePassOpaqueActive = active;
    return result;
}
void verify() {
    LoadedAsset mesh;
    mesh.materials.resize(2);
    mesh.primitives.resize(1);
    auto& primitive = mesh.primitives.front();
    primitive.materialIndex = 1;
    primitive.firstIndex = 12;
    primitive.indexCount = 6;
    primitive.nodeIndex = 0;
    auto& m = mesh.materials.back();
    m.alphaMode = AssetAlphaMode::Mask;
    m.alphaCutoff = .4F;
    m.materialFeatures = MaterialFeatureSilhouetteOutline;
    m.outlineSurface.present = m.outlineSurface.depthPrepass = m.outlineSurface.maskInstanceInterior = true;
    m.referenceDepthStencil = AssetMaterial::ReferenceDepthStencil::Respect;
    auto frame = snapshot();
    SceneMaterialSampling sampling;
    ScenePipelineResources::Outline outline{};
    outline.normal = handle<VkPipeline>(2);
    outline.mirrored = handle<VkPipeline>(3);
    outline.depthMirrored = handle<VkPipeline>(4);
    outline.coverage[1] = handle<VkPipeline>(5);
    outline.depthCoverage[1] = handle<VkPipeline>(6);
    ScenePipelineResources::Depth depth{};
    depth.outline[0][1] = handle<VkPipeline>(7);
    depth.outline[1][1] = handle<VkPipeline>(8);
    std::vector<VkDescriptorSet> sets(8);
    sets[7] = handle<VkDescriptorSet>(9);
    Pass::Bindings bindings{outline, depth.outline, handle<VkPipelineLayout>(1), sampling, sets, 4, 1, false,
                            {handle<VkDescriptorSet>(10), handle<VkDescriptorSet>(11)}};
    Pass::View view{Target::Color, true, false, {true, true}};
    auto resolve = [&mesh](unsigned key) -> Pass::Mesh {
        require(key == 1, "selected span");
        return {mesh, 2, 20};
    };
    auto record = [&](Commands& cmd, SceneSubmissionCounters* counts = nullptr) {
        Pass::record(view, bindings, frame, cmd, frame.visibleSpans, resolve, counts, 1);
    };
    SceneSubmissionCounters counts{};
    Commands color;
    record(color, &counts);
    require(color.pipelines.size() == 1 && color.pipelines[0] == outline.mirrored && color.sets.size() == 1 &&
                color.sets[0] == sets[7],
            "fixed set");
    require(counts.descriptorSetBinds == 1 && counts.pipelineBinds == 1 && counts.pushConstantUpdates == 6 &&
                counts.drawCalls == 3,
            "counters");
    require(color.draws.size() == 3 && color.draws[0].first == 1 && color.draws[0].count == 2 &&
                color.draws[0].tile == UINT32_MAX && color.draws[1].tile == 3 && color.draws[2].tile == 4 &&
                color.draws[1].opacity == .5F,
            "mask batches");
    const auto expected =
        MaterialFeatureSilhouetteOutline | kTemporalMaterialSamples | kTemporalAlphaCoverage;
    require(color.read<unsigned>(8) == expected && color.read<unsigned>(120) == 29 &&
                color.read<unsigned>(124) == 3 && color.read<float>(128) == 2 && color.read<float>(144) == -1,
            "push values");
    for (unsigned i = 1; i <= color.calls; ++i) {
        Commands broken;
        broken.fail = i;
        bool failed = false;
        try {
            record(broken);
        } catch (const Interrupted&) {
            failed = true;
        }
        require(failed, "interruption");
        Commands retry;
        record(retry);
        require(retry.draws.size() == 3 && retry.bytes == color.bytes, "retry");
    }
    Commands inner, outer;
    outer.nested = [&] { record(inner); };
    record(outer);
    require(inner.bytes == color.bytes && outer.bytes == color.bytes &&
                inner.draws.size() == outer.draws.size(),
            "nested record");
    bindings.indexed = true;
    m.coverageTexture.present = true;
    Commands coverage;
    record(coverage);
    require(coverage.sets.empty() && coverage.pipelines.at(0) == outline.coverage[1], "indexed coverage");
    outline.depth = handle<VkPipeline>(10);
    outline.coverage[0] = handle<VkPipeline>(11);
    outline.depthCoverage[0] = handle<VkPipeline>(12);
    outline.resolvedColor = {handle<VkPipeline>(13), handle<VkPipeline>(14)};
    outline.resolvedCoverage = {handle<VkPipeline>(15), handle<VkPipeline>(16)};
    for (bool mirror : {false, true}) {
        const auto side = mirror ? 1u : 0u;
        for (bool active : {false, true}) {
            const auto sample = snapshot(active, mirror);
            for (bool textured : {false, true}) {
                m.coverageTexture.present = textured;
                const auto strict = textured ? outline.coverage[side] : (mirror ? outline.mirrored : outline.normal);
                const auto equal = textured ? outline.resolvedCoverage[side] : outline.resolvedColor[side];
                const auto check = [&](Target target, VkPipeline expectedPipeline) {
                    view.target = target;
                    Commands captured;
                    Pass::record(view, bindings, sample, captured, sample.visibleSpans, resolve, nullptr, 1);
                    require(captured.pipelines.at(0) == expectedPipeline, "conditional shell depth");
                };
                m.outlineSurface.maskInstanceInterior = false;
                m.outlineSurface.depthPrepass = true;
                check(Target::Color, active ? equal : strict);
                check(Target::SnapshotDepth, textured ? outline.depthCoverage[side] :
                      (mirror ? outline.depthMirrored : outline.depth));
                check(Target::ReferenceDepth, depth.outline[0][side]);
                m.outlineSurface.depthPrepass = false;
                check(Target::Color, strict);
                m.outlineSurface.present = false;
                check(Target::Color, strict);
                m.outlineSurface.present = m.outlineSurface.depthPrepass = true;
                m.outlineSurface.maskInstanceInterior = true;
                check(Target::Color, strict);
            }
        }
    }
    view.target = Target::SnapshotDepth;
    Commands snapshotDepth;
    record(snapshotDepth);
    require(snapshotDepth.pipelines.at(0) == outline.depthCoverage[1] && snapshotDepth.draws.size() == 2,
            "depth batches");
    view.target = Target::ReferenceDepth;
    for (bool stencil : {false, true}) {
        view.stencil = stencil;
        Commands reference;
        record(reference);
        require(reference.pipelines.at(0) == depth.outline[stencil ? 1 : 0][1] &&
                    reference.draws.at(0).tile == 29 && reference.read<unsigned>(116) == expected,
                "reference stencil");
    }
    view.projection = false;
    Commands skipped;
    record(skipped);
    require(!skipped.calls, "depth disabled");
    view.target = Target::Color;
    record(skipped);
    require(skipped.pipelines.at(0) == outline.mirrored, "ordinary color");
    view.projection = true;
    bindings.indexed = false;
    bindings.slot = 2;
    Commands invalid;
    bool rejected = false;
    try {
        record(invalid);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    require(rejected && !invalid.calls, "slot guard");
    bindings.slot = 1;
    bindings.materialCount = 3;
    rejected = false;
    try {
        record(invalid);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    require(rejected && !invalid.calls, "material guard");
    bindings.materialCount = 4;
    m.materialFeatures |= MaterialFeatureMirroredCoarseUv;
    rejected = false;
    try {
        record(invalid);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected && invalid.draws.empty(), "UV variant missing");
    m.materialFeatures = MaterialFeatureSilhouetteOutline;
    for (unsigned i = 0; i < 3; ++i) {
        m.showcasePlatform = i == 0 ? 1.F : 0.F;
        m.materialClass = i == 1 ? AssetMaterialClass::Overlay : AssetMaterial{}.materialClass;
        m.alphaMode = i == 2 ? AssetAlphaMode::Blend : AssetAlphaMode::Mask;
        Commands filtered;
        record(filtered);
        require(!filtered.calls, "material filter");
    }
    std::cout << color.calls
              << " interruptions, retry, reentry, texture modes, three targets and masks passed\n";
}
} // namespace
int main() {
    try {
        verify();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
