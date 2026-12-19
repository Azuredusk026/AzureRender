#include "render/graph/RenderGraphSnapshot.hpp"

#include <stdexcept>

namespace azurerender {
namespace {
using Snapshot = RenderGraphSnapshot;
using Pass = std::optional<RenderGraph::PassId>;

// Copy synchronization scopes only. Resource references use declaration IDs.
template<class Scope>
Snapshot::Barrier describe(Snapshot::Point point, Pass pass, RenderGraph::ResourceId id, const Scope& scope) {
    return {point, pass, id, scope.srcStageMask, scope.dstStageMask, scope.srcAccessMask, scope.dstAccessMask,
            scope.ownership.source, scope.ownership.destination, std::nullopt, std::nullopt};
}

void append(Snapshot& result, Snapshot::Point point, Pass pass, const RenderGraphBarrier& entry) {
    if (result.resources[entry.resource].kind == Snapshot::Kind::Logical) return;
    auto barrier = describe(point, pass, entry.resource, entry.image);
    barrier.oldLayout = entry.image.oldLayout;
    barrier.newLayout = entry.image.newLayout;
    result.barriers.push_back(barrier);
}

void append(Snapshot& result, Snapshot::Point point, Pass pass, const RenderGraphBufferBarrier& entry) {
    result.barriers.push_back(describe(point, pass, entry.resource, entry.buffer));
}
} // namespace

RenderGraphSnapshot RenderGraph::snapshot() const {
    if (!compiled_) throw std::logic_error("Compile the render graph before inspection");
    Snapshot result;
    result.splitQueues = splitQueues_;
    result.realized = !needsResourceRealization();
    result.executionOrder = executionOrder_;
    result.passes.reserve(passes_.size());
    for (const auto& pass : passes_) {
        result.passes.push_back({pass.name, std::nullopt, pass.queue, false, pass.graphicsPass,
                                 pass.recordingChunks.size(), pass.reads, pass.writes, pass.uses});
    }
    for (std::size_t index = 0; index < executionOrder_.size(); ++index)
        result.passes[executionOrder_[index]].position = index;
    for (const auto id : sideEffects_) result.passes[id].sideEffect = true;
    describeDependencies(result);

    const auto lifetimes = measureLifetimes();
    const auto plan = planTransientSlots(lifetimes);
    result.resources.resize(resources_.size());
    for (ResourceId id = 0; id < resources_.size(); ++id) {
        const auto& source = resources_[id];
        const auto& life = lifetimes[id];
        auto& resource = result.resources[id];
        resource.name = source.name;
        resource.transient = source.transient != UINT32_MAX;
        resource.output = life.retained;
        if (isBuffer(id)) resource.kind = Snapshot::Kind::Buffer;
        else if (resource.transient || source.initial.image) resource.kind = Snapshot::Kind::Image;
        else resource.kind = Snapshot::Kind::Logical;
        if (life.first == SIZE_MAX) continue;
        resource.firstUse = life.first;
        resource.lastUse = life.last;
        if (resource.transient) {
            resource.slot = plan.slots[id];
            if (plan.handoffs[id] != UINT32_MAX) resource.handoff = plan.handoffs[id];
        }
    }

    // Mirror execute(): ownership operations are outside ordinary before-pass batches.
    using Point = Snapshot::Point;
    const auto ownership = [&](const OwnershipBatch& batch, Point point, Pass pass = std::nullopt) {
        for (const auto& image : batch.images) append(result, point, pass, image);
        for (const auto& buffer : batch.buffers) append(result, point, pass, buffer);
    };
    ownership(initialRelease_, Point::InitialRelease);
    auto image = barriers_.begin();
    auto buffer = bufferBarriers_.begin();
    for (const auto pass : executionOrder_) {
        while (buffer != bufferBarriers_.end() && buffer->pass == pass)
            append(result, Point::BeforePass, pass, *buffer++);
        while (image != barriers_.end() && image->pass == pass)
            append(result, Point::BeforePass, pass, *image++);
        if (splitQueues_) ownership(releases_[pass], Point::AfterPass, pass);
    }
    ownership(finalAcquire_, Point::FinalAcquire);
    ownership(restoreLayouts_, Point::RestoreImport);
    return result;
}

} // namespace azurerender
