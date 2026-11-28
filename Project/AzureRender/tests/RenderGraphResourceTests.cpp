#include "render/RenderGraph.hpp"
#include "render/TransientResourcePool.hpp"
#include "rhi/NullRhi.hpp"

#include <iostream>
#include <stdexcept>

using namespace azurerender;

static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

static void testTransientAliases() {
    rhi::NullRhi backend;
    TransientResourcePool pool(backend.allocator());
    RenderGraph graph;
    auto scratch = [&](const char* name, VkDeviceSize size = 64) {
        return graph.createTransientBuffer(name, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    };
    const auto a = scratch("temporary A");
    const auto b = scratch("temporary B");
    const auto c = scratch("live across passes");
    const auto d = scratch("different size", 128);
    const auto e = scratch("published output");
    const auto init = graph.addPass("init");
    graph.use(init, a, RenderGraphUsage::Storage, true);
    graph.use(init, c, RenderGraphUsage::Storage, true);
    graph.use(init, e, RenderGraphUsage::Storage, true);
    graph.markOutput(e);
    const auto last = graph.addPass("consume A");
    graph.use(last, a, RenderGraphUsage::Storage, false);
    const auto next = graph.addPass("produce B");
    graph.dependsOn(next, last);
    graph.use(next, b, RenderGraphUsage::Storage, true);
    graph.use(next, d, RenderGraphUsage::Storage, true);
    graph.use(next, c, RenderGraphUsage::Storage, false);
    graph.markSideEffect(next);
    std::string error;
    if (!graph.compile(error)) throw std::runtime_error(error);
    graph.realizeResources(pool, 4);
    if (graph.buffer(a) != graph.buffer(b)) throw std::runtime_error("Compatible disjoint buffers must share a lease");
    if (graph.buffer(b) == graph.buffer(c) || graph.buffer(b) == graph.buffer(d) ||
        graph.buffer(b) == graph.buffer(e)) throw std::runtime_error("Aliasing violated compatibility or lifetime");
    bool synchronized = false;
    for (const auto& barrier : graph.bufferBarriers())
        if (barrier.pass == next && barrier.resource == b)
            synchronized = (barrier.buffer.srcStageMask & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) &&
                           (barrier.buffer.srcAccessMask & VK_ACCESS_MEMORY_WRITE_BIT);
    if (!synchronized) throw std::runtime_error("Missing alias handoff");
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    pool.retireFrame(3);
    pool.trim();
    if (pool.liveCount() != 4) throw std::runtime_error("In-flight alias slot was retired early");
    pool.retireFrame(4);
    pool.trim();
    if (pool.liveCount()) throw std::runtime_error("Retired slots must all release");
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.extent = {16, 8, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    RenderGraph images;
    const auto old = images.createTransientImage("first image", image);
    const auto newer = images.createTransientImage("next image", image);
    ++image.extent.width;
    const auto different = images.createTransientImage("wider image", image);
    const auto p = images.addPass("store first");
    const auto q = images.addPass("sample first");
    const auto t = images.addPass("replace image");
    images.use(p, old, RenderGraphUsage::Storage, true);
    images.use(q, old, RenderGraphUsage::Sampled, false);
    images.dependsOn(t, q);
    images.use(t, newer, RenderGraphUsage::Storage, true);
    images.use(t, different, RenderGraphUsage::Storage, true);
    if (!images.compile(error)) throw std::runtime_error(error);
    images.realizeResources(pool, 5);
    if (images.image(old) != images.image(newer) || images.image(old) == images.image(different))
        throw std::runtime_error("Image alias lifetime or shape mismatch");
    images.execute(&recorder);
    pool.retireFrame(5);
    pool.trim();
    if (pool.liveCount()) throw std::runtime_error("Image alias leaked");
}

int main() {
    try {
        testTransientAliases();
        rhi::NullGpuAllocator allocator;
        TransientResourcePool pool(allocator);
        std::string error;
        RenderGraph uninitialized;
        auto missing = uninitialized.createTransientBuffer("unset", 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        uninitialized.use(uninitialized.addPass("read"), missing, RenderGraphUsage::Storage, false);
        check(!uninitialized.compile(error) && error.find("unset") != std::string::npos,
              "A virtual buffer must be written before a read");

        VkImageCreateInfo desc{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        desc.imageType = VK_IMAGE_TYPE_2D;
        desc.extent = {16, 16, 1};
        desc.arrayLayers = 2;
        desc.mipLevels = 1;
        desc.format = VK_FORMAT_R8G8B8A8_UNORM;
        desc.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        desc.samples = VK_SAMPLE_COUNT_1_BIT;
        rhi::NullRhi offline;
        check(!offline.supportsImage(desc), "Unknown device capabilities select the caller's fallback");
        std::vector<int> calls;
        RenderGraph graph;
        const auto color = graph.createTransientImage("view-color", desc);
        const auto scratch = graph.createTransientBuffer("discarded", 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto output = graph.createTransientBuffer("view-output", 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto seed = graph.addPass("base color", [&] { calls.push_back(0); });
        const auto produce = graph.addPass("current color", [&] { calls.push_back(1); });
        const auto dead = graph.addPass("dead", [&] { calls.push_back(2); });
        const auto consume = graph.addPass("compose", [&] { calls.push_back(3); });
        const auto callback = graph.addPass("notify", [&] { calls.push_back(4); });
        graph.use(seed, color, RenderGraphUsage::Storage, true);
        graph.use(produce, color, RenderGraphUsage::Storage, true);
        graph.use(dead, scratch, RenderGraphUsage::Storage, true);
        graph.use(consume, color, RenderGraphUsage::Sampled, false);
        graph.use(consume, output, RenderGraphUsage::Storage, true);
        graph.dependsOn(callback, consume);
        graph.markOutput(output);
        graph.markSideEffect(callback);
        check(graph.compile(error), "Compiles a live virtual graph");
        check(graph.executionOrder() == std::vector<RenderGraph::PassId>{seed, produce, consume, callback},
              "Roots retain writes that may preserve previous content, and declared side effects");
        rhi::NullCommandRecorder recorder;
        bool rejected = false;
        try { graph.execute(&recorder); } catch (const std::logic_error&) { rejected = true; }
        check(rejected && calls.empty(), "Live virtual resources must be realized before callbacks");
        allocator.allocationFailureAfter = 1;
        rejected = false;
        try { graph.realizeResources(pool, 5); } catch (const std::bad_alloc&) { rejected = true; }
        pool.trim();
        check(rejected && allocator.statistics().liveImages == 0 && allocator.statistics().liveBuffers == 0,
              "An allocation failure rolls back only staged resources");
        allocator.allocationFailureAfter = -1;
        graph.realizeResources(pool, 5);
        graph.execute(&recorder);
        check(calls == std::vector<int>{0, 1, 3, 4}, "Live callbacks preserve the compiled order");
        check(allocator.statistics().liveImages == 1 && allocator.statistics().liveBuffers == 1,
              "Discarded passes require no allocation");
        const auto image = graph.image(color);
        check(image != VK_NULL_HANDLE && graph.buffer(output) != VK_NULL_HANDLE
              && graph.barriers()[0].image.layerCount == 2,
              "The image barrier covers both layers");
        check(recorder.calls.size() == 4 && recorder.calls[0].name == "imageBarrier"
              && recorder.calls[1].name == "imageBarrier"
              && recorder.calls[2].name == "bufferBarrier" && recorder.calls[3].name == "imageBarrier",
              "NullRhi records barriers at the same compiled pass boundaries");

        auto external = allocator.createImage(desc, false);
        rhi::ImageBarrierDesc initial{};
        initial.image = external.image;
        initial.layerCount = 2;
        RenderGraph previous;
        const auto persisted = previous.importImage("persistent history", initial);
        previous.use(previous.addPass("write history"), persisted, RenderGraphUsage::Storage, true);
        check(previous.compile(error), "Compiles an external history write");
        previous.execute(&recorder);

        RenderGraph history;
        initial.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        initial.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        initial.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        const auto prior = history.importImage("externally retained history", initial);
        const auto next = history.createTransientImage("new frame color", desc);
        const auto nextPass = history.addPass("read history");
        history.use(nextPass, prior, RenderGraphUsage::Sampled, false);
        history.use(nextPass, next, RenderGraphUsage::Storage, true);
        check(history.compile(error), "Imported history remains readable");
        history.realizeResources(pool, 6);
        check(history.image(next) != image, "In-flight images use different allocations");
        pool.retireFrame(4);
        pool.trim();
        check(allocator.statistics().liveImages == 3, "Unsignaled leases survive trimming");
        pool.retireFrame(6);
        pool.trim();
        check(allocator.statistics().liveImages == 1 && allocator.statistics().liveBuffers == 0,
              "Completed leases can be released and external history remains owned by the caller");
        allocator.destroyImage(external);

        RenderGraph batch;
        const auto first = batch.createTransientImage("first", desc);
        const auto second = batch.createTransientImage("second", desc);
        const auto batchPass = batch.addPass("write images");
        batch.use(batchPass, first, RenderGraphUsage::Storage, true);
        batch.use(batchPass, second, RenderGraphUsage::Storage, true);
        check(batch.compile(error), "Compile two image barriers in one pass");
        batch.realizeResources(pool, 7);
        rhi::NullCommandRecorder batchRecorder;
        batch.execute(&batchRecorder);
        check(batchRecorder.imageBarrierBatches == 1 && batchRecorder.calls.size() == 2
              && batchRecorder.calls[0].name == "imageBarrier" && batchRecorder.calls[1].name == "imageBarrier",
              "Batch keeps the scalar backend's order and coverage");
        pool.retireFrame(7);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
