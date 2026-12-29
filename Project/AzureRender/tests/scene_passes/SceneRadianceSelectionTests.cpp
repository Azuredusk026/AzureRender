#include "render/scene_passes/SceneRadianceSelection.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace azurerender;
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class Error, class Func>
void reject(Func call) {
    try { call(); } catch (const Error&) { return; }
    throw std::runtime_error("Operation should have failed");
}

void materials() {
    AssetMaterial plain;
    plain.materialClass = AssetMaterialClass::Generic;
    plain.alphaMode = AssetAlphaMode::Opaque;
    plain.materialFeatures = 0;
    require(SceneRadianceSelection::accepts(plain), "Ordinary opaque surface rejected");
    for (int i = 0; i < 6; ++i) {
        auto m = plain;
        switch (i) {
        case 0: m.alphaMode = AssetAlphaMode::Blend; break;
        case 1: m.materialClass = AssetMaterialClass::Face; break;
        case 2: m.faceSdf.highlight.present = true; break;
        case 3: m.coverageTexture.present = true; break;
        case 4: m.nprDiffuse.screenLightingNormal = true; break;
        case 5:
            m.unlitTextureLayers.present = true;
            m.unlitTextureLayers.submission = UnlitTextureLayers::Submission::OpaqueOverlay;
            break;
        }
        require(!SceneRadianceSelection::accepts(m), "Ineligible material entered fast region");
    }
}

void exercise(rhi::NullRhi& backend, const std::string& shaders) {
    auto& memory = static_cast<rhi::NullGpuAllocator&>(backend.allocator());
    constexpr VkExtent2D extent{16,16};
    SurfaceRadianceCache cache(backend, extent, 2, 65536, false, true, 16);
    SceneRadianceSelection selection;
    rhi::RenderPassDesc pass;
    pass.attachments.resize(1);
    pass.attachments.front().format = VK_FORMAT_D32_SFLOAT;
    pass.attachments.front().isDepth = true;
    pass.depthAttachment = 0;
    const auto live = memory.statistics();
    const auto initialize = [&](VkFormat format = VK_FORMAT_D32_SFLOAT) {
        selection.initialize(backend, memory, cache, 2, extent, format, &pass, shaders);
    };
    for (int failure : {0, 1}) {
        memory.allocationFailureAfter = failure;
        reject<std::bad_alloc>([&]{ initialize(); });
        memory.allocationFailureAfter = -1;
        require(!selection.enabled() && !selection.validationPass() && !selection.copyPass() &&
                memory.statistics().liveImages == live.liveImages, "Failed depth setup leaked resources");
    }
    constexpr auto stride = sizeof(VkDrawIndexedIndirectCommand);
    auto source = memory.createBuffer(16 * stride, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    ScreenSpaceReflectionSettings ssr;
    ssr.enabled = true;
    const auto prepare = [&](unsigned slot, unsigned capacity = 8, unsigned count = 4, bool lit = true,
                              unsigned isolation = 0, unsigned effect = 0) {
        selection.prepare(slot, &source, capacity, count, ssr, lit, isolation, effect);
    };
    initialize(VK_FORMAT_D16_UNORM);
    prepare(0);
    require(!selection.indirect(0) && !selection.validationPass(), "Unsupported depth must use full draws");
    initialize();
    require(selection.copyPass() && selection.validationPass() &&
            selection.validationDepth(0) != selection.validationDepth(1), "Missing per-slot validation targets");
    auto depth = memory.createImage2D(16,16,VK_FORMAT_D32_SFLOAT,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    const auto view = backend.createImageView(depth.image, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
    const auto tableLayout = backend.createDescriptorSetLayout({});
    const VkDescriptorSetLayout group[] = {tableLayout, tableLayout, tableLayout};
    const auto pipelineLayout = backend.createPipelineLayoutForSets(group, 3, nullptr);
    const auto tablePool = backend.createDescriptorPool({{}, 8});
    const auto sets = backend.allocateDescriptorSets(tablePool, tableLayout, 4);
    const auto frameSets = backend.allocateDescriptorSets(tablePool, tableLayout, 4);
    const auto bind = [&](unsigned slot) {
        return selection.bind(slot, depth.image, view, pipelineLayout, VK_NULL_HANDLE, VK_NULL_HANDLE, sets, 2,
                              {frameSets[2 * slot], frameSets[2 * slot + 1]});
    };
    const auto writes = [&] {
        return std::count_if(backend.calls.begin(), backend.calls.end(),
            [](const auto& c) { return c.name == "writeDescriptorImage"; });
    };
    prepare(0);
    require(selection.active(0, true) && !selection.active(0, false), "Depth split prerequisite ignored");
    const auto initialWrites = writes();
    const auto first = bind(0);
    (void)bind(0);
    require(writes() == initialWrites + 2, "Depth binding cache must update precisely one slot");
    const auto original = *selection.indirect(0);
    prepare(1);
    const auto other = bind(1);
    require(original.buffer != selection.indirect(1)->buffer && writes() == initialWrites + 4,
            "Slots share commands or descriptors");
    prepare(0);
    require(selection.indirect(0)->buffer == original.buffer, "Unchanged capacity rebuilt output");
    rhi::NullCommandRecorder commands;
    reject<std::logic_error>([&]{ selection.record(commands, first); });
    require(commands.calls.empty(), "Stale ticket emitted commands");
    const auto same = bind(0);
    prepare(0, 16);
    reject<std::logic_error>([&]{ selection.recordDepthCopy(commands, same); });
    const auto changed = *selection.indirect(0);
    require(changed.buffer != original.buffer && changed.size == 32 * stride &&
            changed.fastOffset == 16 * stride, "Capacity change did not rebuild indirect regions");
    const auto ready = bind(0);
    selection.recordDepthCopy(commands, ready);
    const auto validation = selection.validationDescription(ready);
    require(validation.renderPass == selection.validationPass() && validation.clearValues.empty(),
            "Validation must retain copied depth");
    selection.record(commands, ready);
    reject<std::logic_error>([&]{ selection.record(commands, ready); });
    const auto countCalls = [&](const char* name) {
        return std::count_if(commands.calls.begin(), commands.calls.end(),
            [&](const auto& c){ return c.name == name; });
    };
    require(countCalls("imageBarrier") == 2 && countCalls("draw") == 1 &&
            countCalls("dispatch") == 2 && countCalls("bufferBarrier") == 7, "Missing synchronization or dispatch");
    const auto& last = commands.calls.back();
    require(last.name == "bufferBarrier" &&
            last.detail.find("dstAccess=" + std::to_string(VK_ACCESS_INDIRECT_COMMAND_READ_BIT)) != std::string::npos &&
            last.detail.find("dstStage=" + std::to_string(VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT)) != std::string::npos,
            "Selected output was not published to indirect draws");
    commands.drawIndexedIndirect(changed.buffer, changed.fastOffset, 4, stride);
    commands.drawIndexedIndirect(changed.buffer, 0, 4, stride);
    require(countCalls("drawIndexedIndirect") == 2, "Expected fast and full regions");
    selection.record(commands, other);
    prepare(1);
    const auto oldPool = bind(1);
    const auto oldWrites = writes();
    selection.invalidateBindings();
    reject<std::logic_error>([&]{ selection.record(commands, oldPool); });
    for (unsigned slot : {1U, 0U}) {
        prepare(slot);
        (void)bind(slot);
        (void)bind(slot);
    }
    require(writes() == oldWrites + 4, "Replacement pool needs fresh depth bindings in both slots");
    for (unsigned reason = 0; reason < 6; ++reason) {
        prepare(0, 16);
        const auto stale = bind(0);
        ssr.enabled = reason != 0;
        ssr.strength = reason == 1 ? 0.F : 1.F;
        if (reason == 5) selection.prepare(0, nullptr, 0, 0, ssr, true, 0, 0);
        else prepare(0, 16, 4, reason != 2, reason == 3 ? 6 : 0, reason == 4 ? 1 : 0);
        require(!selection.indirect(0) && selection.fallback() == "view-or-snapshot-policy",
                "Ineligible view retained a prepared ticket");
        reject<std::logic_error>([&]{ selection.record(commands, stale); });
        ssr.enabled = true;
        ssr.strength = 1.F;
    }
    prepare(0, 8, 9);
    require(!selection.indirect(0) && !selection.fallback().empty(), "Invalid capacity needs fallback");
    prepare(0, 16, 17);
    require(!selection.indirect(0) && !selection.fallback().empty(), "Predicate capacity ignored");
    memory.allocationFailureAfter = 0;
    prepare(0, 16);
    memory.allocationFailureAfter = -1;
    require(!selection.indirect(0) && !selection.fallback().empty(), "Allocation failure needs fallback");
    prepare(0, 16);
    require(selection.indirect(0) && selection.fallback().empty(), "Recovery failed");
    const auto expired = bind(0);
    selection.reset();
    initialize();
    prepare(0, 16);
    reject<std::logic_error>([&]{ selection.record(commands, expired); });
    selection.reset();
    selection.reset();
    backend.destroyDescriptorPool(tablePool);
    backend.destroyPipelineLayout(pipelineLayout);
    backend.destroyDescriptorSetLayout(tableLayout);
    backend.destroyImageView(view);
    memory.destroyImage(depth);
    memory.destroyBuffer(source);
    require(memory.statistics().liveImages == live.liveImages &&
            memory.statistics().liveBuffers == live.liveBuffers, "Borrowed cache affected by reset");
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected compiled shader directory");
    materials();
    rhi::NullRhi backend;
    exercise(backend, argv[1]);
    const auto& stats = backend.allocator().statistics();
    require(!stats.liveBuffers && !stats.liveImages, "Selection lifecycle leaked allocations");
    std::cout << "Radiance selection: two slots, depth replay, policy, synchronization and recovery passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
