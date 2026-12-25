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
    if (plan_.phase == Phase::Declaring) throw std::logic_error("Compile the render graph before inspection");
    Snapshot result;
    result.splitQueues = plan_.splitQueues;
    result.realized = !needsResourceRealization();
    result.executionOrder = plan_.order;
    result.groups = plan_.groups;
    result.passes.reserve(passes_.size());
    for (const auto& pass : passes_) {
        result.passes.push_back({pass.name, std::nullopt, pass.queue, false, pass.graphicsPass,
                                 pass.recordingChunks.size(), pass.reads, pass.writes, pass.uses, {}, {}});
        if (pass.groupId != UINT32_MAX) {
            auto& member = result.passes.back();
            member.graphics = true;
            member.groupId = pass.groupId;
            member.subpassIndex = pass.subpassIndex;
        }
    }
    for (std::size_t index = 0; index < plan_.order.size(); ++index)
        result.passes[plan_.order[index]].position = index;
    for (const auto id : sideEffects_) result.passes[id].sideEffect = true;
    describeDependencies(result);

    const auto lifetimes = measureLifetimes();
    const auto allocation = planTransientSlots(lifetimes);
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
            resource.slot = allocation.slots[id];
            if (allocation.handoffs[id] != UINT32_MAX) resource.handoff = allocation.handoffs[id];
        }
    }

    // Mirror execute(): ownership operations are outside ordinary before-pass batches.
    using Point = Snapshot::Point;
    const auto ownership = [&](const OwnershipBatch& batch, Point point, Pass pass = std::nullopt) {
        for (const auto& image : batch.images) append(result, point, pass, image);
        for (const auto& buffer : batch.buffers) append(result, point, pass, buffer);
    };
    ownership(plan_.initialRelease, Point::InitialRelease);
    auto image = plan_.imageBarriers.begin();
    auto buffer = plan_.bufferBarriers.begin();
    for (const auto pass : plan_.order) {
        while (buffer != plan_.bufferBarriers.end() && buffer->pass == pass)
            append(result, Point::BeforePass, pass, *buffer++);
        while (image != plan_.imageBarriers.end() && image->pass == pass)
            append(result, Point::BeforePass, pass, *image++);
        if (plan_.splitQueues) ownership(plan_.releases[pass], Point::AfterPass, pass);
    }
    ownership(plan_.finalAcquire, Point::FinalAcquire);
    ownership(plan_.restoreLayouts, Point::RestoreImport);
    return result;
}

} // namespace azurerender
