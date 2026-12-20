#include "render/RenderGraph.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"
#include "render/TransientResourcePool.hpp"
#include "render/FrameHold.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

static void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

static void compilationBoundaries() {
    using namespace azurerender;
    RenderGraph graph;
    const auto buffer = graph.createTransientBuffer("vertices", 256,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const auto write = graph.addCommandPass("deform", [](rhi::ICommandRecorder&) {});
    const auto draw = graph.addCommandPass("draw", [](rhi::ICommandRecorder&) {});
    graph.use(write, buffer, RenderGraphUsage::Storage, true);
    graph.use(draw, buffer, RenderGraphUsage::VertexBuffer, false);
    graph.setQueue(write, RenderGraphQueue::AsyncCompute);
    graph.setQueue(draw, RenderGraphQueue::AsyncCompute);
    const auto noPlan = [&] {
        return graph.executionOrder().empty() && graph.barriers().empty() && graph.bufferBarriers().empty()
            && !graph.needsResourceRealization() && !graph.usesComputeQueue();
    };
    std::string error;
    check(!graph.compile(error, 0, 1) && error.find("draw") != std::string::npos,
          "Reject graphics usage in compute after processing a legal buffer write");
    check(noPlan(), "Failed synchronization must not publish a partial plan");

    graph.setQueue(draw, RenderGraphQueue::Graphics);
    check(graph.compile(error, 0, 1) && error.empty() && graph.usesComputeQueue()
          && graph.needsResourceRealization(), "Corrected graph can be compiled again");
    graph.markSideEffect(draw);
    check(noPlan(), "Editing a compiled graph must invalidate all derived results");
    check(graph.compile(error) && !graph.usesComputeQueue(), "A replacement single-queue plan must be independent");

    rhi::NullRhi backend;
    TransientResourcePool pool(backend.allocator());
    graph.realizeResources(pool, 1);
    const auto bound = graph.buffer(buffer);
    const auto rejects = [](auto edit) {
        try { edit(); } catch (const std::logic_error&) { return true; }
        return false;
    };
    check(rejects([&] { graph.addPass("late"); }) && rejects([&] { graph.markOutput(buffer); })
          && rejects([&] { graph.setQueue(draw, RenderGraphQueue::AsyncCompute); })
          && rejects([&] { graph.write(write, buffer); }), "A bound graph cannot change its declarations");
    check(!graph.compile(error) && graph.passes().size() == 2 && graph.buffer(buffer) == bound
          && pool.liveCount() == 1 && graph.snapshot().realized, "Rejected edits must preserve the bound plan");
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    pool.retireFrame(1);
}

static void mixedDependencyReasons() {
    using namespace azurerender;
    RenderGraph graph;
    const auto image = graph.addResource("previous");
    const auto key = graph.addResource("key");
    const auto result = graph.addResource("result");
    const auto producer = graph.addPass("prepare");
    const auto consumer = graph.addPass("publish");
    graph.read(producer, image);
    graph.write(producer, key);
    // The first reason orders only. The second must also retain the producer.
    graph.write(consumer, image);
    graph.write(consumer, key);
    graph.write(consumer, result);
    graph.markOutput(result);
    std::string error;
    check(graph.compile(error) && graph.executionOrder() == std::vector<RenderGraph::PassId>{producer, consumer},
          "An ordering edge cannot hide a later required dependency");
    check(graph.snapshot().edges.size() == 2, "Each resource must retain its own dependency reason");
}

static void recordingBoundaries() {
    using namespace azurerender;
    RenderGraph graph;
    rhi::ImageBarrierDesc image{};
    image.image = reinterpret_cast<VkImage>(std::uintptr_t{42});
    image.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    const auto output = graph.importImage("swapchain", image, VK_NULL_HANDLE, true);
    bool called = false;
    const auto submit = graph.addPass("attachment", [&] {
        called = true;
        throw std::runtime_error("recording failed");
    });
    graph.attachment(submit, output, RenderGraphUsage::ColorAttachment, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    std::string error;
    check(graph.compile(error) && graph.barriers().empty(), "Only the final layout restoration needs a recorder");
    bool rejected = false;
    try { graph.execute(); } catch (const std::logic_error&) { rejected = true; }
    check(rejected && !called, "Recorder validation must precede callbacks, including restore-only work");

    rhi::NullCommandRecorder recorder;
    bool propagated = false;
    try { graph.execute(&recorder); } catch (const std::runtime_error&) { propagated = true; }
    check(called && propagated, "An exception from a callback must reach the caller");
    graph.addPass("retry");
    check(graph.compile(error), "A failed callback must not leave the graph locked");

    RenderGraph active;
    bool blocked = false;
    active.addPass("observe", [&] {
        check(!blocked, "Unexpected re-entry into an executing callback");
        try { active.addResource("late"); } catch (const std::logic_error&) { blocked = true; }
        check(blocked, "A callback cannot invalidate its own execution plan");
        check(!active.compile(error), "A callback cannot replace the plan being recorded");
        bool recursive = false;
        try { active.execute(); } catch (const std::logic_error&) { recursive = true; }
        check(recursive, "Recursive execution of the same instance must be rejected");
    });
    check(active.compile(error), "Compile the recording guard fixture");
    active.execute();
    check(active.resources().empty() && active.executionOrder().size() == 1, "Rejected edits preserve declarations");
}

static void recordingCallbacks() {
    using namespace azurerender;
    std::string error;
    RenderGraph graph;
    std::vector<int> events;
    graph.addPass("host", [&] { events.push_back(2); });
    check(graph.compile(error), "Compile host-only graph");
    const auto boundary = [&](RenderGraph::PassId, bool begin) { events.push_back(begin ? 1 : 3); };
    graph.execute(nullptr, {}, false, boundary);
    check(events == std::vector<int>({1, 2, 3}), "Host-only execution preserves pass boundaries");
    events.clear();

    // Attachment load operations can clear a target without any draw calls.
    const auto clear = graph.addGraphicsPass("clear", {}, {}, [&](auto&) { events.push_back(4); });
    check(graph.compile(error), "Compile clear-only pass");
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder, {}, false, boundary);
    check(recorder.calls.size() == 2 && recorder.calls[0].name == "beginRenderPass" &&
              recorder.calls[1].name == "endRenderPass" && events == std::vector<int>({1, 2, 3, 1, 4, 3}),
          "Empty draws must keep the render pass and its completion callback");
    events.clear();
    bool rejected = false;
    try { graph.execute(nullptr, {}, false, boundary); } catch (const std::logic_error&) { rejected = true; }
    check(rejected && events.empty(), "The complete plan needs validation before the first host pass");

    // Both the primary and secondary command paths call the stored function directly.
    check(static_cast<bool>(graph.passes()[clear].recordCommands), "Clear-only callbacks must be callable");
    graph.execute(&recorder, [&](auto id) {
        check(id == clear, "Only the graphics pass can delegate");
        graph.passes()[id].recordCommands(recorder);
        events.push_back(5);
        return true;
    });
    check(recorder.calls.size() == 2 && events == std::vector<int>({2, 5, 4}),
          "A delegated clear invokes the completion callback exactly once");

    rejected = false;
    try { graph.addCommandPass("missing", {}, true); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && graph.passes().size() == 2, "Reject an empty command before registering it");
    rejected = false;
    try { graph.setRecordingChunks(clear, {[](auto&) {}, {}}); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && graph.executionOrder().size() == 2 && graph.passes()[clear].recordingChunks.empty(),
          "An invalid chunk must leave the previous plan usable");
}

static void inspectLifetimeAndEdges() {
    using namespace azurerender;
    using Snapshot = RenderGraphSnapshot;
    rhi::NullRhi backend;
    TransientResourcePool pool(backend.allocator());
    Snapshot saved;
    std::weak_ptr<int> callbackOwner;
    {
        RenderGraph graph;
        const auto a = graph.createTransientBuffer("temporary", 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto b = graph.createTransientBuffer("published", 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto dead = graph.createTransientBuffer("unused", 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto sortKey = graph.addResource("key");
        const auto prepare = graph.addPass("prepare");
        const auto dropped = graph.addPass("debug-only");
        auto owner = std::make_shared<int>(0);
        callbackOwner = owner;
        const auto shade = graph.addPass("shade", [owner] { ++*owner; });
        const auto output = graph.addPass("submit");
        graph.use(prepare, a, RenderGraphUsage::Storage, true);
        graph.write(prepare, sortKey);
        graph.use(dropped, dead, RenderGraphUsage::Storage, true);
        graph.read(dropped, sortKey);
        graph.use(shade, a, RenderGraphUsage::Storage, false);
        graph.dependsOn(output, shade);
        graph.write(output, sortKey);
        graph.use(output, b, RenderGraphUsage::Storage, true);
        graph.markOutput(b);
        std::string error;
        check(graph.compile(error), "Compile diagnostic graph");
        const auto plan = graph.snapshot();
        check(!plan.realized && plan.passes.size() == 4 && plan.resources.size() == 4, "Inspect before realization");
        check(plan.executionOrder == std::vector<std::uint32_t>{prepare, shade, output},
              "Write-after-read ordering must not keep an unused reader alive");
        check(!plan.passes[dropped].position && plan.passes[shade].position == 1, "Culled and active pass positions");
        check(!plan.resources[dead].firstUse && !plan.resources[dead].slot, "Culled buffers never occupy a slot");
        check(plan.resources[a].firstUse == 0 && plan.resources[a].lastUse == 1 &&
              plan.resources[b].firstUse == 2 && plan.resources[b].output, "Lifetime in the executable order");
        check(plan.resources[a].slot == 0 && plan.resources[b].slot == 0 &&
              plan.resources[b].handoff == output && !plan.resources[a].handoff, "One transient handoff");
        const auto edge = [&](auto kind, auto from, auto to, std::optional<std::uint32_t> resource) {
            return std::any_of(plan.edges.begin(), plan.edges.end(), [&](const auto& e) {
                return e.kind == kind && e.from == from && e.to == to && e.resource == resource;
            });
        };
        check(edge(Snapshot::Dependency::Explicit, shade, output, std::nullopt) &&
              edge(Snapshot::Dependency::ReadAfterWrite, prepare, shade, a) &&
              edge(Snapshot::Dependency::WriteAfterRead, dropped, output, sortKey) &&
              edge(Snapshot::Dependency::WriteAfterWrite, prepare, output, sortKey), "Explain edge causes");
        graph.realizeResources(pool, 1);
        saved = graph.snapshot();
        check(saved.realized && graph.buffer(a) == graph.buffer(b) && pool.liveCount() == 1, "Match the physical plan");
        check(std::any_of(saved.barriers.begin(), saved.barriers.end(), [=](const auto& barrier) {
            return barrier.pass == output && barrier.resource == b &&
                   barrier.srcStages == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        }), "Report the realized alias barrier");
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        check(*owner == 1, "Inspection must not invoke callbacks");
    }
    check(callbackOwner.expired() && saved.passes.at(2).name == "shade", "Snapshot must not retain callbacks");
    pool.retireFrame(1);
    RenderGraph broken;
    const auto pass = broken.addPass("cycle");
    broken.dependsOn(pass, pass);
    std::string error;
    check(!broken.compile(error), "Invalid schedule must fail");
    bool rejected = false;
    try { (void)broken.snapshot(); } catch (const std::logic_error&) { rejected = true; }
    check(rejected, "Do not publish an incomplete schedule");
}

int main() {
    try {
        using namespace azurerender;
        compilationBoundaries();
        mixedDependencyReasons();
        recordingBoundaries();
        recordingCallbacks();
        inspectLifetimeAndEdges();
        {
            FrameHold hold;
            const FrameHoldView first{17, 1280, 720};
            const FrameHoldView resize{17, 1920, 1080};
            const FrameHoldView other{18, 1920, 1080};
            check(hold.plan(false, first) == FrameHoldAction::Live, "Active view should draw normally");
            check(hold.plan(true, first) == FrameHoldAction::Capture, "First enabled frame captures");
            hold.captured(first);
            check(hold.plan(true, first) == FrameHoldAction::Replay, "Held view replays its capture");
            check(hold.plan(true, resize) == FrameHoldAction::Capture, "Resize discards incompatible pixels");
            hold.captured(resize);
            check(hold.plan(true, other) == FrameHoldAction::Capture, "Scene change discards prior view pixels");
            check(hold.plan(true, {18, 0, 1080}) == FrameHoldAction::Live, "Invalid extent skips capture");
            check(hold.plan(false, resize) == FrameHoldAction::Live, "Cancelled request restores live output");
            check(hold.plan(true, resize) == FrameHoldAction::Capture, "New request may not reuse cancelled pixels");
        }
        {
            RenderGraph graph;
            rhi::ImageBarrierDesc initial{};
            initial.image = reinterpret_cast<VkImage>(static_cast<std::uintptr_t>(45));
            const auto image = graph.importImage("lut", initial);
            const auto compute = graph.addCommandPass("build", [](auto&) {});
            graph.setQueue(compute, RenderGraphQueue::AsyncCompute);
            graph.use(compute, image, RenderGraphUsage::Storage, true);
            const auto sample = graph.addCommandPass("sample", [](auto&) {});
            graph.use(sample, image, RenderGraphUsage::Sampled, false);
            std::string error;
            check(graph.compile(error, 3, 5), "Image ownership plan failed");
            const auto state = graph.snapshot();
            check(state.splitQueues && state.barriers.size() == 4 &&
                  state.barriers.front().point == RenderGraphSnapshot::Point::InitialRelease &&
                  state.barriers[2].point == RenderGraphSnapshot::Point::AfterPass &&
                  state.barriers[2].pass == compute && state.barriers[2].srcFamily == 5 &&
                  state.barriers[2].dstFamily == 3, "Ownership release belongs to the producing queue");
            check(graph.barriers().size() == 2 && graph.barriers()[0].image.ownership.source == 3
                  && graph.barriers()[0].image.ownership.destination == 5
                  && graph.barriers()[1].image.ownership.source == 5 && graph.barriers()[1].image.ownership.destination == 3,
                  "Image queue families did not follow graph consumers");
            rhi::NullCommandRecorder graphics, asynchronous;
            graph.execute(&graphics, {}, false, {}, [&](RenderGraphQueue queue) -> rhi::ICommandRecorder& {
                return queue == RenderGraphQueue::Graphics ? graphics : asynchronous;
            });
            check(graphics.calls.size() == 2 && asynchronous.calls.size() == 2,
                  "Each image transfer requires a release and an acquire");
            check(graph.compile(error, 3, 3) && !graph.usesComputeQueue()
                  && graph.barriers()[0].image.ownership.source == VK_QUEUE_FAMILY_IGNORED,
                  "Single-family fallback retained an ownership transfer");
        }
        {
            RenderGraph timed;std::vector<int> events;
            timed.addPass("host",[&]{events.push_back(2);});
            const auto graphics=timed.addGraphicsPass("graphics",{},[&](rhi::ICommandRecorder&){events.push_back(99);},[&](rhi::ICommandRecorder&){events.push_back(4);});
            std::string error;check(timed.compile(error),"Timed graph compiles");rhi::NullCommandRecorder recorder;
            timed.execute(&recorder,[&](RenderGraph::PassId pass){check(pass==graphics,"Only command callbacks delegate");events.push_back(3);return true;},false,[&](RenderGraph::PassId,bool begin){events.push_back(begin?1:5);});
            check(events==std::vector<int>({1,2,5,1,3,4,5}),"Primary pass boundaries include host commands, delegated commands and after-pass work");
        }

        {
            RenderGraph chunks;
            rhi::RenderPassBeginDesc description{};
            std::vector<int> order;
            const auto pass = chunks.addGraphicsPass("chunks", description,
                [&](rhi::ICommandRecorder&) { order.push_back(99); });
            chunks.setRecordingChunks(pass, {
                [&](rhi::ICommandRecorder&) { order.push_back(1); },
                [&](rhi::ICommandRecorder&) { order.push_back(2); }});
            std::string error;
            check(chunks.compile(error), "chunk graph compiles");
            rhi::NullCommandRecorder recorder;
            chunks.execute(&recorder);
            check(order == std::vector<int>{1, 2}, "chunks replace full callback in stable order");
        }
        {
            RenderGraph commands;
            rhi::NullCommandRecorder recorder;
            commands.addCommandPass("draw", [](rhi::ICommandRecorder& output) {
                output.draw(3);
            });
            std::string diagnostic;
            check(commands.compile(diagnostic), "command graph compiles");
            bool rejected = false;
            try { commands.execute(); }
            catch (const std::logic_error&) { rejected = true; }
            check(rejected, "command graph requires recorder");
            commands.execute(&recorder);
            check(recorder.calls.size() == 1 && recorder.calls[0].name == "draw",
                  "command callback uses supplied recorder");
            bool executedRecorded = false;
            commands.execute(&recorder, [&](RenderGraph::PassId) {
                executedRecorded = true;
                return true;
            });
            check(executedRecorded && recorder.calls.size() == 1,
                  "recorded pass replaces inline recording exactly once");
        }
        RenderGraph graph;
        const auto source = graph.addResource("source");
        const auto trace = graph.addPass("trace");
        const auto taa = graph.addPass("taa");
        graph.use(trace, source, RenderGraphUsage::ColorAttachment, true);
        graph.use(taa, source, RenderGraphUsage::Sampled, false);
        std::string error = "stale diagnostic";
        check(graph.compile(error), "compile trace and taa");
        check(error.empty(), "successful compilation clears stale error");
        check(graph.executionOrder() == std::vector<RenderGraph::PassId>{trace, taa}, "RAW order");
        check(graph.barriers().size() == 2, "two state transitions");
        check(graph.barriers()[0].image.srcStageMask == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, "initial stage is valid");
        check(graph.barriers()[1].image.oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, "track old layout");
        check(graph.barriers()[1].image.srcAccessMask == VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, "track previous writes");
        for (const auto& barrier : graph.barriers()) rhi::validateImageBarrier(barrier.image);
        check(graph.compile(error) && graph.barriers().size() == 2, "recompile does not accumulate barriers");

        // A delayed reader must complete before the next writer (WAR).
        RenderGraph hazards;
        const auto color = hazards.addResource("color");
        const auto dependency = hazards.addResource("dependency");
        const auto a = hazards.addPass("produce");
        const auto b = hazards.addPass("dependency");
        const auto c = hazards.addPass("read");
        const auto d = hazards.addPass("overwrite");
        const auto e = hazards.addPass("consume latest");
        hazards.write(a, color);
        hazards.read(b, color);
        hazards.write(b, dependency);
        hazards.read(c, color);
        hazards.read(c, dependency);
        hazards.write(d, color);
        hazards.read(e, color);
        check(hazards.compile(error), "sequential writers are valid");
        check(hazards.executionOrder() == std::vector<RenderGraph::PassId>{a,b,c,d,e}, "WAR and latest-writer dependencies");

        RenderGraph duplicate;
        const auto target = duplicate.addResource("target");
        const auto pass = duplicate.addPass("pass");
        duplicate.use(pass, target, RenderGraphUsage::ColorAttachment, true);
        duplicate.use(pass, target, RenderGraphUsage::Sampled, false);
        check(!duplicate.compile(error), "conflicting same-pass resource states rejected");
        check(error.find("target") != std::string::npos, "diagnostic identifies resource");
        check(duplicate.executionOrder().empty() && duplicate.barriers().empty(), "failure discards compiled output");
        RenderGraph executable;
        std::vector<int> recorded;
        const auto consumer = executable.addPass("consumer", [&] { recorded.push_back(2); });
        const auto producer = executable.addPass("producer", [&] { recorded.push_back(1); });
        executable.dependsOn(consumer, producer);
        check(executable.compile(error), "explicit dependency compiles");
        executable.execute();
        check(recorded == std::vector<int>{1,2}, "callbacks follow compiled order");
        executable.dependsOn(producer, consumer);
        check(!executable.compile(error), "cycle rejected");
        bool rejected = false;
        try { executable.execute(); } catch (const std::logic_error&) { rejected = true; }
        check(rejected && recorded.size() == 2, "failed graph cannot execute callbacks");

        RenderGraph transfer;
        rhi::ImageBarrierDesc initial{};
        initial.image = reinterpret_cast<VkImage>(static_cast<std::uintptr_t>(42));
        initial.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        initial.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        initial.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        const auto output = transfer.importImage("swapchain", initial);
        rhi::NullCommandRecorder recorder;
        const auto capture = transfer.addPass("capture", [&] { recorder.draw(3); });
        transfer.use(capture, output, RenderGraphUsage::TransferSrc, false);
        const auto present = transfer.addPass("present");
        transfer.use(present, output, RenderGraphUsage::Present, false);
        transfer.dependsOn(present, capture);
        check(transfer.compile(error), "imported image graph compiles");
        check(transfer.barriers()[1].image.oldLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
            && transfer.barriers()[1].image.newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            "restore imported swapchain layout");
        check(transfer.barriers()[0].image.image == initial.image, "barrier binds physical image");
        transfer.execute(&recorder);
        check(recorder.calls.size() == 3 && recorder.calls[0].name == "imageBarrier"
            && recorder.calls[1].name == "draw", "barrier executes before callback");
        transfer.addPass("late mutation");
        rejected = false;
        try { transfer.execute(&recorder); } catch (const std::logic_error&) { rejected = true; }
        check(rejected, "mutation invalidates compiled graph");
        RenderGraph buffers;
        rhi::BufferBarrierDesc bufferState{};
        bufferState.buffer = reinterpret_cast<VkBuffer>(static_cast<std::uintptr_t>(84));
        bufferState.size = 256;
        const auto vertices = buffers.importBuffer("skinned-vertices", bufferState);
        const auto skinning = buffers.addPass("skinning");
        const auto draw = buffers.addPass("draw");
        buffers.use(skinning, vertices, RenderGraphUsage::Storage, true);
        buffers.use(draw, vertices, RenderGraphUsage::VertexBuffer, false);
        check(buffers.compile(error), "compute to vertex buffer compiles");
        check(buffers.bufferBarriers().size() == 2, "buffer transitions use buffer barriers");
        check(buffers.barriers().empty(), "buffer produces no image layout transition");
        const auto& vertexBarrier = buffers.bufferBarriers()[1].buffer;
        check(vertexBarrier.srcStageMask == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
            && vertexBarrier.srcAccessMask == VK_ACCESS_SHADER_WRITE_BIT
            && vertexBarrier.dstAccessMask == VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT,
            "compute storage writes visible to vertex fetch");
        rhi::NullCommandRecorder bufferRecorder;
        buffers.execute(&bufferRecorder);
        check(bufferRecorder.calls.size() == 2 && bufferRecorder.calls[1].name == "bufferBarrier",
            "buffer barriers reach backend");
        RenderGraph indirect;
        const auto parameters = indirect.importBuffer("indirect-parameters", bufferState);
        const auto cull = indirect.addPass("gpu-culling");
        const auto indirectDraw = indirect.addPass("indirect-draw");
        indirect.use(cull, parameters, RenderGraphUsage::Storage, true);
        indirect.use(indirectDraw, parameters, RenderGraphUsage::IndirectBuffer, false);
        check(indirect.compile(error), "compute to indirect graph compiles");
        RenderGraph sortedIndices;
        auto hostState = bufferState;
        hostState.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
        hostState.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        const auto sorted = sortedIndices.importBuffer("sorted-indices", hostState);
        const auto transparent = sortedIndices.addPass("transparent");
        sortedIndices.use(transparent, sorted, RenderGraphUsage::IndexBuffer, false);
        check(sortedIndices.compile(error), "host sorted index graph compiles");
        check(sortedIndices.bufferBarriers()[0].buffer.srcAccessMask == VK_ACCESS_HOST_WRITE_BIT
            && sortedIndices.bufferBarriers()[0].buffer.dstAccessMask == VK_ACCESS_INDEX_READ_BIT,
            "host sorting writes visible to index fetch");
        const auto& indirectBarrier = indirect.bufferBarriers().back().buffer;
        check(indirectBarrier.srcStageMask == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
            && indirectBarrier.srcAccessMask == VK_ACCESS_SHADER_WRITE_BIT
            && indirectBarrier.dstStageMask == VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT
            && indirectBarrier.dstAccessMask == VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
            "compute parameters visible to indirect command fetch");
        RenderGraph readScopes;
        const auto shared=readScopes.importBuffer("shared-read-scope",hostState);
        const auto firstRead=readScopes.addPass("compute-reader");
        const auto secondRead=readScopes.addPass("vertex-reader");
        const auto thirdRead=readScopes.addPass("fragment-reader");
        const auto overwrite=readScopes.addPass("overwrite");
        const auto indexRead=readScopes.addPass("index-reader");
        const auto finalRead=readScopes.addPass("final-vertex-reader");
        readScopes.use(firstRead,shared,RenderGraphUsage::Storage,false);
        readScopes.use(secondRead,shared,RenderGraphUsage::VertexBuffer,false);
        readScopes.use(thirdRead,shared,RenderGraphUsage::FragmentStorage,false);
        readScopes.use(overwrite,shared,RenderGraphUsage::Storage,true);
        readScopes.use(indexRead,shared,RenderGraphUsage::IndexBuffer,false);
        readScopes.use(finalRead,shared,RenderGraphUsage::VertexStorage,false);
        check(readScopes.compile(error),"Multiple reader scopes and later overwrite compile");
        const auto& scopes=readScopes.bufferBarriers();
        check(scopes.size()==3,"Read streaks share one producer visibility barrier");
        const auto firstStages=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        check(scopes[0].pass==firstRead&&scopes[0].buffer.srcStageMask==VK_PIPELINE_STAGE_HOST_BIT
            &&scopes[0].buffer.srcAccessMask==VK_ACCESS_HOST_WRITE_BIT
            &&scopes[0].buffer.dstStageMask==firstStages
            &&scopes[0].buffer.dstAccessMask==(VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT),
            "Producer visibility reaches every stage and access in the read streak");
        check(scopes[1].pass==overwrite&&scopes[1].buffer.srcStageMask==firstStages
            &&scopes[1].buffer.srcAccessMask==(VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT)
            &&scopes[1].buffer.dstAccessMask==VK_ACCESS_SHADER_WRITE_BIT,
            "Overwrite waits for all preceding readers");
        check(scopes[2].pass==indexRead&&scopes[2].buffer.srcStageMask==VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
            &&scopes[2].buffer.srcAccessMask==VK_ACCESS_SHADER_WRITE_BIT
            &&scopes[2].buffer.dstStageMask==(VK_PIPELINE_STAGE_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT)
            &&scopes[2].buffer.dstAccessMask==(VK_ACCESS_INDEX_READ_BIT|VK_ACCESS_SHADER_READ_BIT),
            "A new writer starts an independent complete visibility scope");
        check(readScopes.compile(error)&&readScopes.bufferBarriers().size()==3,"Repeated compilation preserves read scopes");
        RenderGraph attachments;
        const auto hdr = attachments.importImage("hdr", initial);
        const auto opaque = attachments.addPass("opaque");
        const auto post = attachments.addPass("post");
        attachments.attachment(opaque, hdr, RenderGraphUsage::ColorAttachment,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        attachments.use(post, hdr, RenderGraphUsage::Sampled, false);
        check(attachments.compile(error), "render pass attachment graph compiles");
        check(attachments.barriers().size() == 1, "render pass owns attachment transition");
        check(attachments.barriers()[0].image.oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
            && attachments.barriers()[0].image.srcAccessMask == VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            "graph tracks render pass final layout and writes");
        bool threw = false;
        try { graph.read(99, source); } catch (const std::out_of_range&) { threw = true; }
        check(threw, "invalid pass rejected");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
