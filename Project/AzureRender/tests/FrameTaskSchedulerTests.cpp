#include "render/FrameTaskScheduler.hpp"
#include "render/RenderFrameSnapshot.hpp"
#include "rhi/WorkerCommandPools.hpp"
#include "render/GpuCulling.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RecordingPolicy.hpp"
#include "render/DeformedBounds.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include <atomic>
#include <chrono>
#include <array>
#include <thread>
#include <stdexcept>
#include <cassert>
#include <vector>
#include <type_traits>
#include <limits>

static_assert(!std::is_copy_constructible_v<azurerender::RenderFrameSnapshot>);
static_assert(!std::is_move_constructible_v<azurerender::RenderFrameSnapshot>);


namespace {
bool verifyAdaptiveRecording() {
    using namespace azurerender;
    using Mode = RecordingMode;
    for (const char* option : {static_cast<const char*>(nullptr), "", "auto", "serial", "secondary", "unknown"})
        if (recordingMode(true, option) != Mode::Serial) return false;
    if (recordingMode(false, nullptr) != Mode::Secondary ||
        recordingMode(false, "") != Mode::Secondary ||
        recordingMode(false, "unknown") != Mode::Secondary ||
        recordingMode(false, "AUTO") != Mode::Secondary ||
        recordingMode(false, "secondary") != Mode::Secondary ||
        recordingMode(false, "serial") != Mode::Serial ||
        recordingMode(false, "auto") != Mode::Automatic) return false;
    RecordingWorkerPool workers(2);
    RecordingKey key{&workers, nullptr, 1, 4, 16, 0, 1, true};
    RecordingHistory selection;
    for (unsigned i = 1; i <= 3; ++i) {
        if (selection.begin(Mode::Automatic, key, i)) return false;
        selection.finish(2000, 250);
    }
    if (!selection.begin(recordingMode(false, nullptr), key, 4) ||
        selection.begin(Mode::Automatic, key, 5) ||
        selection.begin(recordingMode(true, "auto"), key, 6) ||
        selection.begin(Mode::Automatic, key, 7)) return false;
    auto empty = key;
    empty.chunks = 0;
    if (selection.begin(Mode::Secondary, empty, 8)) return false;
    RecordingHistory light;
    if (light.begin(Mode::Automatic, key, 1)) return false;
    light.finish(100,20);
    if (!light.useExecutionBound(Mode::Automatic,2) || light.useExecutionBound(Mode::Automatic,3) ||
        light.useExecutionBound(Mode::Serial,2) || light.useExecutionBound(Mode::Secondary,2)) return false;
    light.finishBound(2,340);
    if (!light.useExecutionBound(Mode::Automatic,3)) return false;
    light.finishBound(3,1100);
    if (light.useExecutionBound(Mode::Automatic,4)) return false;
    for (unsigned i=4; i<=6; ++i) {
        if (light.begin(Mode::Automatic,key,i)) return false;
        light.finish(2400,190);
    }
    if (!light.begin(Mode::Automatic,key,7)) return false;
    RecordingHistory h;
    std::uint64_t serial = 0;
    const auto frame = [&](bool expectSecondary, double us, double largest = 0) {
        const auto path = h.begin(Mode::Automatic, key, ++serial);
        h.finish(us, largest);
        return path == expectSecondary;
    };
    for (int i = 0; i < 80; ++i) if (!frame(false, 220)) return false;
    for (int i = 0; i < 6; ++i) if (!frame(false, 2700, 2600)) return false;
    if (!frame(false, 3200) || !frame(false, 180) || !frame(false, 1800) ||
        !frame(false, 1900) || !frame(false, 1700) || !frame(true, 1600)) return false;
    for (int i = 0; i < 63; ++i) if (!frame(false, 2000)) return false;
    if (!frame(true, 1000) || !frame(true, 2200) || !frame(true, 1650) ||
        !frame(true, 2400) || !frame(true, 2300) || !frame(false, 3000)) return false;
    for (int reason = 0; reason < 10; ++reason) {
        h = {};
        for (int i = 0; i < 3; ++i) if (!frame(false, 1200)) return false;
        switch (reason) {
            case 0: ++serial; break;
            case 1: ++key.signature; break;
            case 2: ++key.compute; break;
            case 3: ++key.graphics; break;
            case 4: ++key.scenePasses; break;
            case 5: ++key.chunks; break;
            case 6: key.timestamps = !key.timestamps; break;
            case 7: key.resources = &h; break;
            case 8: key.pools = &key; break;
            case 9: if (h.begin(Mode::Serial, key, ++serial)) return false; break;
        }
        if (!frame(false, 2500)) return false;
    }
    h = {};
    for (int i = 0; i < 3; ++i) if (!frame(false, 2200)) return false;
    for (int i = 0; i < 24; ++i) if (!frame(true, 1100)) return false;
    if (!frame(false, 200) || h.begin(Mode::Automatic, key, 0)) return false;
    std::vector<RenderGraphPass> graph(3);
    for (auto& p : graph) p.parallelRecording = true;
    const auto signature = recordingSignature(graph, {0,1,2}, false);
    if (signature == recordingSignature(graph, {0,2,1}, false) ||
        signature == recordingSignature(graph, {0,1,2}, true)) return false;
    graph[1].queue = RenderGraphQueue::AsyncCompute;
    if (signature == recordingSignature(graph, {0,1,2}, false) ||
        recordingWorkload(graph,{0,1,2}, true).chunks != 2) return false;
    {
        RecordingWorkerPool::ViewScope view(workers);
        try { RecordingWorkerPool::ViewScope nested(workers); return false; }
        catch (const std::logic_error&) {}
        for (unsigned i = 1; i <= 3; ++i) {
            if (view.history.begin(Mode::Automatic, key, i)) return false;
            view.history.finish(1400,0);
        }
        view.commit();
    }
    try {
        RecordingWorkerPool::ViewScope failed(workers);
        if (!failed.history.begin(Mode::Automatic,key,4)) return false;
        workers.runWithCaller({[](std::size_t){throw std::runtime_error("record failed");},
                              [](std::size_t){}});
        return false;
    } catch (const std::runtime_error&) {}
    RecordingWorkerPool::ViewScope retry(workers);
    if (retry.history.begin(Mode::Automatic,key,5)) return false;
    std::atomic<bool> rejected{false};
    std::thread other([&] {
        try { RecordingWorkerPool::ViewScope invalid(workers); }
        catch (const std::logic_error&) { rejected = true; }
    });
    other.join();
    return rejected && workers.workerWakeBatches() == 1;
}
}

int main() {
    if (!verifyAdaptiveRecording()) return 1;
    std::vector<azurerender::scene::SceneInstance> sourceInstances(1);
    sourceInstances[0].meshKey = 7;
    const azurerender::SceneInstanceSnapshot instances(sourceInstances, {0}, {{7,0,1}}, {}, {0}, {0});
    sourceInstances[0].meshKey = 9;
    if (instances.instances[0].meshKey != 7 || instances.visibleIndices[0] != 0) return 1;
    bool invalidSnapshotRejected = false;
    try { instances.validateForRecording(); }
    catch (const std::logic_error&) { invalidSnapshotRejected = true; }
    if (!invalidSnapshotRejected) return 1;
    azurerender::RecordingBufferSet validBuffers;
    validBuffers.vertices.resize(8);
    validBuffers.indices.resize(8);
    sourceInstances[0].meshKey = 7;
    const azurerender::SceneInstanceSnapshot validInstances(sourceInstances, {0}, {}, {}, {}, {0}, {}, {}, VK_NULL_HANDLE, 0, {}, validBuffers);
    validInstances.validateForRecording();
    auto colorBuffers=validBuffers;
    colorBuffers.vertexColors.assign(8,reinterpret_cast<VkBuffer>(std::uintptr_t{3}));
    const azurerender::SceneInstanceSnapshot colorSnapshot(sourceInstances,{0},{},{},{},{0},{},{},VK_NULL_HANDLE,0,{},colorBuffers);
    colorBuffers.vertexColors[7]=reinterpret_cast<VkBuffer>(std::uintptr_t{4});
    colorSnapshot.validateForRecording();
    if(colorSnapshot.buffers.vertexColors[7]!=reinterpret_cast<VkBuffer>(std::uintptr_t{3}))return 1;
    colorBuffers.vertexColors.pop_back();bool incompleteColorsRejected=false;
    try{const azurerender::SceneInstanceSnapshot incompleteColors(sourceInstances,{0},{},{},{},{0},{},{},VK_NULL_HANDLE,0,{},colorBuffers);
        incompleteColors.validateForRecording();}catch(const std::logic_error&){incompleteColorsRejected=true;}
    if(!incompleteColorsRejected)return 1;
    std::vector<std::vector<float>> sourceOpacities{{0.4F, 1.0F}};
    const azurerender::SceneInstanceSnapshot opacitySnapshot(sourceInstances, {0}, {}, {}, {}, {0}, {}, {}, VK_NULL_HANDLE, 0, {}, validBuffers, {}, sourceOpacities);
    sourceOpacities[0][0] = 0;
    opacitySnapshot.validateForRecording();
    if (opacitySnapshot.nodeWorldOpacities[0][0] != 0.4F) return 1;
    auto maskBuffers=validBuffers;
    maskBuffers.outlineMaskImage=reinterpret_cast<VkImage>(std::uintptr_t{1});
    bool incompleteMaskRejected=false;
    try {
        const azurerender::SceneInstanceSnapshot incompleteMask(sourceInstances,{0},{},{},{},{0},{},{},VK_NULL_HANDLE,0,{},maskBuffers);
        incompleteMask.validateForRecording();
    } catch(const std::logic_error&) { incompleteMaskRejected=true; }
    if(!incompleteMaskRejected)return 1;
    maskBuffers.outlineMaskFramebuffer=reinterpret_cast<VkFramebuffer>(std::uintptr_t{2});
    maskBuffers.outlineMaskExtent={256,192};maskBuffers.outlineMaskTiles={0};
    const azurerender::SceneInstanceSnapshot maskSnapshot(sourceInstances,{0},{},{},{},{0},{},{},VK_NULL_HANDLE,0,{},maskBuffers);
    maskBuffers.outlineMaskTiles[0]=9;
    maskSnapshot.validateForRecording();
    if(maskSnapshot.buffers.outlineMaskTiles[0]!=0)return 1;
    unsigned invalidOpacityRejected = 0;
    for (const auto value : {-0.1F, 1.1F, std::numeric_limits<float>::quiet_NaN()}) {
        try {
            const azurerender::SceneInstanceSnapshot invalidOpacity(sourceInstances, {0}, {}, {}, {}, {0}, {}, {}, VK_NULL_HANDLE, 0, {}, validBuffers, {}, {{value}});
            invalidOpacity.validateForRecording();
        } catch (const std::logic_error&) { ++invalidOpacityRejected; }
    }
    try {
        const azurerender::SceneInstanceSnapshot missingOpacity(sourceInstances, {0}, {}, {}, {}, {0}, {}, {}, VK_NULL_HANDLE, 0, {}, validBuffers, {}, {{1}, {1}});
        missingOpacity.validateForRecording();
    } catch (const std::logic_error&) { ++invalidOpacityRejected; }
    if (invalidOpacityRejected != 4) return 1;
    bool invalidSpanRejected = false;
    try {
        const azurerender::SceneInstanceSnapshot invalidSpan(sourceInstances, {0}, {{7,0,2}}, {}, {}, {0}, {}, {}, VK_NULL_HANDLE, 0, {}, validBuffers);
        invalidSpan.validateForRecording();
    } catch (const std::out_of_range&) { invalidSpanRejected = true; }
    if (!invalidSpanRejected) return 1;
    azurerender::RecordingGizmoState sourceGizmo;
    sourceGizmo.selectedPrimitive = 3;
    sourceGizmo.translation = {20, 0, 0};
    const azurerender::SceneInstanceSnapshot gizmoSnapshot({}, {}, {}, {}, {}, {}, {}, {}, VK_NULL_HANDLE, 1, sourceGizmo);
    sourceGizmo.selectedPrimitive = 9;
    sourceGizmo.translation[0] = 0;
    if (gizmoSnapshot.gizmo.selectedPrimitive != 3 || gizmoSnapshot.gizmo.translation[0] != 20) return 1;
    constexpr std::uint32_t limit = 65535U * 64U;
    if (azurerender::cullingDispatchBatchSize(limit) != limit
        || azurerender::cullingDispatchBatchSize(limit + 1) != limit
        || azurerender::cullingDispatchBatchSize(1) != 1
        || azurerender::cullingDispatchBatchSize(0) != 0) return 1;
    const auto movedBounds = azurerender::includeTransformedBounds(
        {{-1, -1, -1}, {1, 1, 1}},
        {2,0,0,0, 0,1,0,0, 0,0,1,0, 20,0,0,1});
    if (movedBounds.minimum[0] != -1 || movedBounds.maximum[0] != 22) return 1;
    const auto expanded = azurerender::expandBounds({{-1,-1,-1},{1,1,1}}, 0.5F);
    if (expanded.minimum[2] != -1.5F || expanded.maximum[0] != 1.5F) return 1;
    LoadedAsset morphAsset;
    AssetMaterial displacedMaterial;
    displacedMaterial.materialFeatures = MaterialFeatureBrowOverlay;
    displacedMaterial.featureParameters[0] = 0.5F;
    displacedMaterial.styleParameters[0] = 0.001F;
    morphAsset.materials.push_back(displacedMaterial);
    if (std::abs(azurerender::materialDisplacementMargin(morphAsset) - 0.501F) > 0.00001F) return 1;
    morphAsset.boundsMin = {-1, -1, -1};
    morphAsset.boundsMax = {1, 1, 1};
    AssetVertex vertex;
    vertex.position = {1, 0, 0};
    vertex.morph0 = {4, 0, 0};
    morphAsset.vertices.push_back(vertex);
    if (azurerender::morphBounds(morphAsset, {0.5F, 0}).maximum[0] != 3.0F) return 1;
    morphAsset.hasSkin = true;
    morphAsset.jointMatrices.push_back({1,0,0,0, 0,1,0,0, 0,0,1,0, 10,0,0,1});
    auto scaledMaterialAsset = morphAsset;
    scaledMaterialAsset.jointMatrices[0][0] = 3.0F;
    if (std::abs(azurerender::materialDisplacementMargin(scaledMaterialAsset) - 1.503F) > 0.00001F) return 1;
    if (azurerender::morphBounds(morphAsset, {0.5F, 0}).maximum[0] != 13.0F) return 1;
    {
        azurerender::RecordingWorkerPool workers(4);
        using namespace azurerender;
        std::vector<RenderGraphPass> passes(5);
        for (auto& pass : passes) pass.parallelRecording = true;
        passes[1].recordingChunks.resize(10);
        passes[2].queue = RenderGraphQueue::AsyncCompute;
        passes[2].recordingChunks.resize(4);
        passes[3].parallelRecording = false;
        passes[4].recordingChunks.resize(64);
        const std::vector<RenderGraph::PassId> order{0, 1, 2, 3};
        const auto empty = recordingWorkload(passes, {}, false);
        const auto split = recordingWorkload(passes, order, true);
        const auto joined = recordingWorkload(passes, order, false);
        if (empty.passes || empty.chunks || empty.largestPassChunks) return 1;
        if (split.passes != 2 || split.chunks != 11 || split.largestPassChunks != 10) return 1;
        if (joined.passes != 3 || joined.chunks != 15 || joined.largestPassChunks != 10) return 1;
        const auto heavy = recordingWorkload(passes, {4}, false).chunks;
        if (heavy != 64) return 1;
        std::atomic<int> completed{0};
        const auto before = workers.workerWakeBatches();
        std::vector<RecordingWorkerPool::Task> batch(heavy, [&](std::size_t) { ++completed; });
        batch[1] = [](std::size_t) { throw std::runtime_error("recording failure"); };
        bool propagated = false;
        try { workers.runAdaptive(std::move(batch)); }
        catch (const std::runtime_error&) { propagated = true; }
        if (!propagated || completed != 63 || workers.workerWakeBatches() != before + 1) return 1;
        const auto owner = std::this_thread::get_id();
        if (workers.recordingThreadCount() != 5) return 1;
        std::array<std::atomic<int>, 5> participating{};
        std::atomic<int> callerTasks{0};
        std::atomic<bool> invalidParticipant{false};
        for (int round = 0; round < 100; ++round) {
            std::vector<azurerender::RecordingWorkerPool::Task> tasks;
            tasks.push_back([&](std::size_t index) {
                if (index != 4 || std::this_thread::get_id() != owner)
                    invalidParticipant = true;
                ++callerTasks;
            });
            for (int i = 0; i < 64; ++i) tasks.push_back([&](std::size_t index) {
                if (index >= participating.size()) { invalidParticipant = true; return; }
                if (participating[index].fetch_add(1) != 0) invalidParticipant = true;
                std::this_thread::yield();
                participating[index].fetch_sub(1);
                ++callerTasks;
            });
            workers.runWithCaller(std::move(tasks));
        }
        if (invalidParticipant || callerTasks != 6500) return 1;
        bool callerFailure = false;
        try { workers.runWithCaller({[](std::size_t) { throw std::runtime_error("caller failure"); },
            [&](std::size_t) { ++callerTasks; }}); }
        catch (const std::runtime_error&) { callerFailure = true; }
        if (!callerFailure || callerTasks != 6501) return 1;
        const auto wakeBatches = workers.workerWakeBatches();
        workers.runWithCaller({[&](std::size_t index) {
            if (index != 4 || std::this_thread::get_id() != owner) throw std::runtime_error("Single task left caller");
            ++callerTasks;
        }});
        if (workers.workerWakeBatches() != wakeBatches) return 1;
        if (callerTasks != 6502) return 1;
        const auto adaptiveWakes = workers.workerWakeBatches();
        int adaptiveTasks = 0;
        workers.runAdaptive({[&](std::size_t index) { if (index != 4 || std::this_thread::get_id() != owner) throw std::runtime_error("Adaptive task left caller"); ++adaptiveTasks; },
            [&](std::size_t index) { if (index != 4 || std::this_thread::get_id() != owner) throw std::runtime_error("Adaptive task left caller"); ++adaptiveTasks; }});
        if (adaptiveTasks != 2 || workers.workerWakeBatches() != adaptiveWakes) return 1;
        std::vector<azurerender::RecordingWorkerPool::Task> smallBatch;
        for (int i = 0; i < 5; ++i) smallBatch.push_back([&](std::size_t index) {
            if (index != 4 || std::this_thread::get_id() != owner) invalidParticipant = true;
            ++adaptiveTasks;
        });
        workers.runAdaptive(std::move(smallBatch));
        if (adaptiveTasks != 7 || workers.workerWakeBatches() != adaptiveWakes) return 1;
        bool callerNestedRejected = false;
        workers.runWithCaller({[&](std::size_t) {
            try { workers.runWithCaller({}); }
            catch (const std::logic_error&) { callerNestedRejected = true; }
        }});
        if (!callerNestedRejected) return 1;
        std::mutex overlapMutex;
        std::condition_variable overlapReady;
        bool backgroundRan = false;
        workers.runWithCaller({[&](std::size_t) {
            std::unique_lock<std::mutex> lock(overlapMutex);
            if (!overlapReady.wait_for(lock, std::chrono::seconds(1), [&] { return backgroundRan; }))
                throw std::runtime_error("Caller participation did not overlap a worker");
        }, [&](std::size_t index) {
            std::lock_guard<std::mutex> lock(overlapMutex);
            backgroundRan = index < 4 && std::this_thread::get_id() != owner;
            overlapReady.notify_one();
        }});
        std::atomic<int> executed{0};
        for (int round = 0; round < 100; ++round) {
            std::vector<azurerender::RecordingWorkerPool::Task> tasks;
            for (int i = 0; i < 16; ++i)
                tasks.push_back([&](std::size_t index) {
                    if (index >= 4) throw std::runtime_error("Invalid worker index");
                    ++executed;
                });
            workers.run(std::move(tasks));
        }
        if (executed != 1600) return 1;
        bool failed = false;
        try { workers.run({[](std::size_t) { throw std::runtime_error("failure"); }}); }
        catch (const std::runtime_error&) { failed = true; }
        if (!failed) return 1;
        workers.run({[&](std::size_t) { ++executed; }});
        if (executed != 1601) return 1;
        std::atomic<bool> nestedRejected{false};
        workers.run({[&](std::size_t) {
            try { workers.run({}); }
            catch (const std::logic_error&) { nestedRejected = true; }
        }});
        if (!nestedRejected) return 1;
    }
    azurerender::GpuCullParameters cull;
    cull.planes[0] = {1.0F, 0.0F, 0.0F, 0.0F};
    azurerender::GpuCullBounds outside{{-2.0F, -1.0F, -1.0F, 0.0F},
                                      {-1.0F, 1.0F, 1.0F, 0.0F}};
    VkDrawIndexedIndirectCommand draw{3, 1, 4, 0, 2};
    const auto hidden = azurerender::referenceCullCommand(draw, outside, cull);
    if (hidden.instanceCount != 0 || hidden.firstInstance != 2 || hidden.firstIndex != 4) return 1;
    cull.cullingEnabled = 0;
    if (azurerender::referenceCullCommand(draw, outside, cull).instanceCount != 1) return 1;
    bool invalidPoolsRejected = false;
    try { azurerender::rhi::WorkerCommandPools pools(VK_NULL_HANDLE, 0, 2, 4); }
    catch (const std::invalid_argument&) { invalidPoolsRejected = true; }
    if (!invalidPoolsRejected) return 1;
    azurerender::RenderSettings settings;
    settings.outline.strength = 0.25F;
    azurerender::SceneFrameData input;
    input.renderSettings = &settings;
    input.cameraPosition[0] = 2.0F;
    const azurerender::RenderFrameSnapshot snapshot(input);
    settings.outline.strength = 0.75F;
    input.cameraPosition[0] = 9.0F;
    if (snapshot.frame().renderSettings->outline.strength != 0.25F
        || snapshot.frame().cameraPosition[0] != 2.0F) return 1;
    azurerender::FrameTaskScheduler scheduler;
    std::vector<int> order;
    scheduler.add(2, [&] { order.push_back(2); });
    scheduler.add(1, [&] { order.push_back(1); });
    scheduler.add(2, [&] { order.push_back(3); });
    scheduler.runDeterministic();
    assert((order == std::vector<int>{1, 2, 3}));
    std::atomic<int> count{0};
    for (int i = 0; i < 64; ++i) scheduler.add(i, [&] { ++count; });
    scheduler.runParallel(4);
    if (count != 64) return 1;
    scheduler.runParallel(4);
    if (count != 64) return 1;
    scheduler.add(0, [] { throw std::runtime_error("task failure"); });
    scheduler.add(1, [&] { ++count; });
    bool failed = false;
    try { scheduler.runParallel(2); }
    catch (const std::runtime_error&) { failed = true; }
    if (!failed || count != 65) return 1;
    scheduler.runParallel(2);
    if (count != 65) return 1;
    std::array<std::atomic<int>, 4> active{};
    std::atomic<bool> overlap{false};
    for (int i = 0; i < 128; ++i) {
        scheduler.addWorkerTask(i, [&](std::size_t worker) {
            if (worker >= active.size()) { overlap = true; return; }
            if (active[worker].fetch_add(1) != 0) overlap = true;
            std::this_thread::yield();
            active[worker].fetch_sub(1);
        });
    }
    scheduler.runParallel(4);
    if (overlap) return 1;
}
