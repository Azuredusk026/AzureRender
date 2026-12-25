#include "render/RenderGraph.hpp"
#include "render/TransientResourcePool.hpp"

#include <algorithm>
#include <stdexcept>
#include <limits>
#include <utility>

namespace azurerender {

void RenderGraph::beginEdit() {
    if (executing_) throw std::logic_error("Cannot edit a render graph during execution");
    if (plan_.phase == Phase::Realized)
        throw std::logic_error("A realized render graph belongs to one submission");
    if (plan_.phase == Phase::Compiled) plan_ = {};
}

RenderGraph::ResourceId RenderGraph::addResource(std::string name) {
    beginEdit();
    resources_.push_back({std::move(name), {}, {}});
    return static_cast<ResourceId>(resources_.size() - 1);
}

RenderGraph::ResourceId RenderGraph::importBuffer(
    std::string name, const rhi::BufferBarrierDesc& initial) {
    if (initial.buffer == VK_NULL_HANDLE || initial.size == 0)
        throw std::invalid_argument("Imported buffer requires handle and nonempty range");
    const auto id = addResource(std::move(name));
    resources_[id].initialBuffer = initial;
    return id;
}

RenderGraph::ResourceId RenderGraph::importImage(
    std::string name, const rhi::ImageBarrierDesc& initial, VkImageView view, bool restoreLayout) {
    if (initial.image == VK_NULL_HANDLE) throw std::invalid_argument("Imported image is null");
    const auto id = addResource(std::move(name));
    resources_[id].initial = initial;
    resources_[id].view = view;
    resources_[id].restoreImportLayout = restoreLayout;
    return id;
}

RenderGraph::ResourceId RenderGraph::addTransient(
    std::string name, const TransientDescription& description) {
    transient_.push_back(description);
    try {
        const auto id = addResource(std::move(name));
        resources_[id].transient = static_cast<std::uint32_t>(transient_.size() - 1);
        return id;
    } catch (...) {
        transient_.pop_back();
        throw;
    }
}

RenderGraph::ResourceId RenderGraph::createTransientImage(
    std::string name, const VkImageCreateInfo& description, VkImageAspectFlags aspect) {
    TransientResourcePool::validateImage(description);
    if (!aspect) throw std::invalid_argument("Transient image requires an aspect");
    const auto id = addTransient(std::move(name), {description});
    auto& initial = resources_[id].initial;
    initial.aspectMask = aspect;
    initial.mipLevels = description.mipLevels;
    initial.layerCount = description.arrayLayers;
    return id;
}

RenderGraph::ResourceId RenderGraph::createTransientBuffer(
    std::string name, VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible) {
    if (!size || !usage) throw std::invalid_argument("Invalid transient buffer description");
    const auto id = addTransient(std::move(name), {{}, size, usage, hostVisible});
    resources_[id].initialBuffer.size = size;
    return id;
}

bool RenderGraph::isBuffer(ResourceId id) const {
    const auto& resource = resources_[id];
    return resource.initialBuffer.buffer != VK_NULL_HANDLE
        || (resource.transient != UINT32_MAX && transient_[resource.transient].bufferSize);
}

void RenderGraph::markOutput(ResourceId resource) {
    if (resource >= resources_.size()) throw std::out_of_range("Invalid render graph output");
    beginEdit();
    outputs_.push_back(resource);
}

void RenderGraph::markSideEffect(PassId pass) {
    if (pass >= passes_.size()) throw std::out_of_range("Invalid render graph side effect");
    beginEdit();
    sideEffects_.push_back(pass);
}

bool RenderGraph::TransientDescription::compatible(const TransientDescription& other) const {
    if (bufferSize || other.bufferSize)
        return bufferSize == other.bufferSize && bufferUsage == other.bufferUsage &&
               !hostVisible && !other.hostVisible;
    return image.flags == other.image.flags && image.imageType == other.image.imageType &&
           image.format == other.image.format && image.tiling == other.image.tiling &&
           image.usage == other.image.usage && image.samples == other.image.samples &&
           image.mipLevels == other.image.mipLevels && image.arrayLayers == other.image.arrayLayers &&
           image.extent.width == other.image.extent.width && image.extent.height == other.image.extent.height &&
           image.extent.depth == other.image.extent.depth;
}

std::vector<RenderGraph::Lifetime> RenderGraph::measureLifetimes() const {
    std::vector<Lifetime> lifetimes(resources_.size());
    for (std::size_t pos = 0; pos < plan_.order.size(); ++pos) {
        const auto& pass = passes_[plan_.order[pos]];
        const auto touch = [&](ResourceId id) {
            auto& life = lifetimes[id];
            life.first = std::min(life.first, pos);
            life.last = pos;
        };
        for (const auto id : pass.reads) touch(id);
        for (const auto id : pass.writes) touch(id);
        for (const auto& use : pass.uses) {
            auto& life = lifetimes[use.resource];
            if (life.first == pos && use.write && use.attachmentFinalLayout == VK_IMAGE_LAYOUT_UNDEFINED)
                life.canDiscard = true;
        }
    }
    for (const auto id : outputs_) lifetimes[id].retained = true;
    return lifetimes;
}

RenderGraph::TransientPlan RenderGraph::planTransientSlots(const std::vector<Lifetime>& lifetimes) const {
    auto ordered = plan_.liveTransient;
    std::stable_sort(ordered.begin(), ordered.end(), [&](ResourceId left, ResourceId right) {
        return lifetimes[left].first < lifetimes[right].first;
    });
    TransientPlan plan;
    plan.slots.resize(resources_.size());
    plan.handoffs.resize(resources_.size(), UINT32_MAX);
    std::vector<std::size_t> ends;
    // Consumers outside the graph may still need a marked output.
    for (const auto id : ordered) {
        const auto& life = lifetimes[id];
        const auto& desc = transient_[resources_[id].transient];
        const auto last = life.retained ? plan_.order.size() : life.last;
        std::size_t slot = 0;
        for (; slot < ends.size(); ++slot) {
            const auto& previous = resources_[plan.owners[slot]];
            if (!plan_.splitQueues && life.canDiscard && ends[slot] < life.first &&
                previous.initial.aspectMask == resources_[id].initial.aspectMask &&
                desc.compatible(transient_[previous.transient])) break;
        }
        if (slot == ends.size()) {
            plan.owners.push_back(id);
            ends.push_back(last);
        } else {
            plan.handoffs[id] = plan_.order[life.first];
            ends[slot] = last;
        }
        plan.slots[id] = slot;
    }
    return plan;
}

void RenderGraph::realizeResources(TransientResourcePool& pool, std::uint64_t submission) {
    if (plan_.phase != Phase::Compiled)
        throw std::logic_error("Transient realization requires a fresh compiled graph");
    if (plan_.liveTransient.empty()) return;
    std::vector<std::size_t> imageSlots(passes_.size(), 0);
    std::vector<std::size_t> bufferSlots(passes_.size(), 0);
    std::vector<TransientResourceLease> staged;
    const auto allocation = planTransientSlots(measureLifetimes());
    staged.reserve(allocation.owners.size());
    try {
        for (const auto id : allocation.owners) {
            const auto& description = transient_[resources_[id].transient];
            staged.push_back(description.bufferSize
                ? pool.acquireBuffer(description.bufferSize, description.bufferUsage, description.hostVisible, submission)
                : pool.acquireImage(description.image, false, submission));
        }
    } catch (...) {
        for (const auto& lease : staged) pool.cancelUnsubmitted(lease);
        throw;
    }
    for (const auto id : plan_.liveTransient) {
        auto& resource = resources_[id];
        const auto& lease = staged[allocation.slots[id]];
        resource.initial.image = lease.image.image;
        resource.initialBuffer.buffer = lease.buffer.buffer;
    }
    // A new logical resource may discard the contents of its physical slot,
    // but its first write must still wait for every previous user of the slot.
    const auto synchronizeAlias = [&](auto& barrier, PassId pass, ResourceId id) {
        if (allocation.handoffs[id] != pass) return;
        barrier.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    };
    for (auto& barrier : plan_.imageBarriers) {
        synchronizeAlias(barrier.image, barrier.pass, barrier.resource);
        barrier.image.image = image(barrier.resource);
        if (barrier.image.image != VK_NULL_HANDLE)
            plan_.passImageBarriers[barrier.pass][imageSlots[barrier.pass]++] = barrier.image;
    }
    for (auto& barrier : plan_.bufferBarriers) {
        synchronizeAlias(barrier.buffer, barrier.pass, barrier.resource);
        barrier.buffer.buffer = buffer(barrier.resource);
        plan_.passBufferBarriers[barrier.pass][bufferSlots[barrier.pass]++] = barrier.buffer;
    }
    plan_.phase = Phase::Realized;
}

RenderGraph::PassId RenderGraph::addPass(std::string name, std::function<void()> record) {
    beginEdit();
    RenderGraphPass pass{};
    pass.name = std::move(name);
    pass.record = std::move(record);
    passes_.push_back(std::move(pass));
    return static_cast<PassId>(passes_.size() - 1);
}

bool RenderGraph::valid(
    const PassId pass,
    const ResourceId resource,
    std::string& error) const {
    if (pass >= passes_.size()) {
        error = "render graph pass id is out of range";
        return false;
    }
    if (resource >= resources_.size()) {
        error = "render graph resource id is out of range";
        return false;
    }
    return true;
}

void RenderGraph::read(const PassId pass, const ResourceId resource) {
    std::string error;
    if (!valid(pass, resource, error)) throw std::out_of_range(error);
    beginEdit();
    passes_[pass].reads.push_back(resource);
}

void RenderGraph::write(const PassId pass, const ResourceId resource) {
    std::string error;
    if (!valid(pass, resource, error)) throw std::out_of_range(error);
    beginEdit();
    passes_[pass].writes.push_back(resource);
}

void RenderGraph::use(
    const PassId pass,
    const ResourceId resource,
    const RenderGraphUsage usage,
    const bool isWrite) {
    std::string error;
    if (!valid(pass, resource, error)) throw std::out_of_range(error);
    if(usage==RenderGraphUsage::DepthReadAttachment&&isWrite)
        throw std::invalid_argument("Read-only depth cannot declare writes");
    beginEdit();
    auto& node = passes_[pass];
    auto& accesses = isWrite ? node.writes : node.reads;
    accesses.push_back(resource);
    try {
        node.uses.push_back({resource, usage, isWrite});
    } catch (...) {
        accesses.pop_back();
        throw;
    }
}

void RenderGraph::attachment(PassId pass, ResourceId resource,
                             RenderGraphUsage usage, VkImageLayout finalLayout, bool transitionBeforeLoad) {
    if ((usage != RenderGraphUsage::ColorAttachment && usage != RenderGraphUsage::DepthAttachment&&usage!=RenderGraphUsage::DepthReadAttachment)
        || finalLayout == VK_IMAGE_LAYOUT_UNDEFINED)
        throw std::invalid_argument("Attachment requires valid usage and final layout");
    use(pass, resource, usage, usage!=RenderGraphUsage::DepthReadAttachment);
    passes_[pass].uses.back().attachmentFinalLayout = finalLayout;
    passes_[pass].uses.back().transitionBeforeLoad = transitionBeforeLoad;
}

void RenderGraph::dependsOn(PassId pass, PassId prerequisite) {
    if (pass >= passes_.size() || prerequisite >= passes_.size())
        throw std::out_of_range("Invalid pass dependency");
    beginEdit();
    passes_[pass].dependencies.push_back(prerequisite);
}

RenderGraph::PassId RenderGraph::addCommandPass(std::string name,
    std::function<void(rhi::ICommandRecorder&)> record, bool parallelRecording) {
    if (!record) throw std::invalid_argument("A command pass requires a recording callback");
    const auto pass = addPass(std::move(name));
    passes_[pass].recordCommands = std::move(record);
    passes_[pass].parallelRecording = parallelRecording;
    return pass;
}

RenderGraph::PassId RenderGraph::addGraphicsPass(std::string name,
    rhi::RenderPassBeginDesc renderPass,
    std::function<void(rhi::ICommandRecorder&)> draws,
    std::function<void(rhi::ICommandRecorder&)> after) {
    // A clear-only pass still runs its attachment operations and completion hook.
    if (!draws) draws = [](rhi::ICommandRecorder&) {};
    const auto pass = addCommandPass(std::move(name), std::move(draws), true);
    passes_[pass].renderPass = std::move(renderPass);
    passes_[pass].graphicsPass = true;
    passes_[pass].afterRenderPass = std::move(after);
    return pass;
}

void RenderGraph::setRecordingChunks(PassId pass,
    std::vector<std::function<void(rhi::ICommandRecorder&)>> chunks) {
    if (pass >= passes_.size() || !passes_[pass].graphicsPass)
        throw std::invalid_argument("Recording chunks require a graphics pass");
    for (const auto& chunk : chunks)
        if (!chunk) throw std::invalid_argument("A recording chunk requires a callback");
    beginEdit();
    passes_[pass].recordingChunks = std::move(chunks);
}

void RenderGraph::setQueue(PassId pass, RenderGraphQueue queue) {
    auto& target = passes_.at(pass);
    if (queue == RenderGraphQueue::AsyncCompute && (target.graphicsPass || !target.recordCommands))
        throw std::invalid_argument("An async compute pass requires a command recorder");
    beginEdit();
    target.queue = queue;
}

void RenderGraph::recordOwnership(const OwnershipBatch& batch, rhi::ICommandRecorder& recorder) const {
    for (const auto& entry : batch.images) {
        auto barrier = entry.image;
        barrier.image = image(entry.resource);
        if (barrier.image) recorder.imageBarrier(barrier);
    }
    for (const auto& entry : batch.buffers) {
        auto barrier = entry.buffer;
        barrier.buffer = buffer(entry.resource);
        if (barrier.buffer) recorder.bufferBarrier(barrier);
    }
}

void RenderGraph::execute(rhi::ICommandRecorder* recorder,
    const std::function<bool(PassId)>& executeRecorded, bool useFullInlineCallback,
    const std::function<void(PassId, bool)>& passBoundary,
    const std::function<rhi::ICommandRecorder&(RenderGraphQueue)>& selectQueue) const {
    if (executing_) throw std::logic_error("Recursive render graph execution");
    if (plan_.phase == Phase::Declaring) throw std::logic_error("Render graph must compile before execution");
    if (needsResourceRealization())
        throw std::logic_error("Render graph transient resources must be realized before execution");
    struct RecordingScope {
        bool& active;
        ~RecordingScope() { active = false; }
    } scope{executing_};
    executing_ = true;
    if (!recorder) {
        // Check the exact batches used by the recording path before running any callbacks.
        if (plan_.splitQueues || !plan_.restoreLayouts.images.empty())
            throw std::logic_error("Queue transfers and layout restoration require a command recorder");
        for (const auto pass : plan_.order) {
            if (!plan_.passBufferBarriers[pass].empty() || !plan_.passImageBarriers[pass].empty() ||
                passes_[pass].recordCommands || passes_[pass].recordMember)
                throw std::logic_error("Pass requires a command recorder: " + passes_[pass].name);
        }
        for (const auto pass : plan_.order) {
            if (passBoundary) passBoundary(pass, true);
            if (const auto& record = passes_[pass].record) record();
            if (passBoundary) passBoundary(pass, false);
        }
        return;
    }
    if (plan_.splitQueues) {
        if (!selectQueue) throw std::logic_error("A split render graph requires a queue submission recorder");
        recordOwnership(plan_.initialRelease, selectQueue(RenderGraphQueue::Graphics));
    }
    for (const auto pass : plan_.order) {
        if (plan_.splitQueues) recorder = &selectQueue(passes_[pass].queue);
        if (passBoundary) passBoundary(pass, true);
        const auto& buffers = plan_.passBufferBarriers[pass];
        if (!buffers.empty()) recorder->bufferBarriers(buffers.data(), buffers.size());
        const auto& images = plan_.passImageBarriers[pass];
        if (!images.empty()) recorder->imageBarriers(images.data(), images.size());
        const auto& node = passes_[pass];
        if (node.recordMember) node.recordMember(*recorder, plan_.groups[node.groupId], node.subpassIndex);
        if (node.record) node.record();
        if (node.recordCommands) {
            if (!(executeRecorded && executeRecorded(pass))) {
                if (node.graphicsPass) recorder->beginRenderPass(node.renderPass);
                if (useFullInlineCallback || node.recordingChunks.empty()) {
                    node.recordCommands(*recorder);
                } else {
                    for (const auto& chunk : node.recordingChunks) chunk(*recorder);
                }
                if (node.graphicsPass) recorder->endRenderPass();
            }
            if (node.afterRenderPass) node.afterRenderPass(*recorder);
        }
        if (plan_.splitQueues) recordOwnership(plan_.releases[pass], *recorder);
        if (passBoundary) passBoundary(pass, false);
    }
    if (plan_.splitQueues) {
        recorder = &selectQueue(RenderGraphQueue::Graphics);
        recordOwnership(plan_.finalAcquire, *recorder);
    }
    if (!plan_.restoreLayouts.images.empty()) recordOwnership(plan_.restoreLayouts, *recorder);
}

bool RenderGraph::compile(std::string& error, std::uint32_t graphicsFamily, std::uint32_t computeFamily) {
    if (executing_) {
        error = "Cannot compile a render graph during execution";
        return false;
    }
    if (plan_.phase == Phase::Realized) {
        error = "A realized render graph belongs to one submission";
        return false;
    }
    beginEdit();
    error.clear();
    ExecutionPlan candidate;
    if (!compileGroups(candidate, error)) return false;
    if (!buildSchedule(candidate.order, error)) return false;
    if (!buildSynchronization(candidate, error, graphicsFamily, computeFamily)) return false;

    if (!transient_.empty()) {
        std::vector<bool> live(resources_.size(), false);
        for (const auto pass : candidate.order) {
            for (const auto id : passes_[pass].reads) live[id] = true;
            for (const auto id : passes_[pass].writes) live[id] = true;
        }
        for (ResourceId id = 0; id < resources_.size(); ++id)
            if (live[id] && resources_[id].transient != UINT32_MAX) candidate.liveTransient.push_back(id);
    }
    candidate.phase = Phase::Compiled;
    plan_ = std::move(candidate);
    return true;
}

}  // namespace azurerender
