#include "render/RenderGraph.hpp"
#include "rhi/QueueOwnership.hpp"
#include "render/TransientResourcePool.hpp"

#include <algorithm>
#include <stdexcept>
#include <queue>
#include <limits>

namespace azurerender {

RenderGraph::ResourceId RenderGraph::addResource(std::string name) {
    compiled_ = false;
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
    outputs_.push_back(resource);
    compiled_ = false;
}

void RenderGraph::markSideEffect(PassId pass) {
    if (pass >= passes_.size()) throw std::out_of_range("Invalid render graph side effect");
    sideEffects_.push_back(pass);
    compiled_ = false;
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

RenderGraph::TransientPlan RenderGraph::planTransientSlots() const {
    struct Lifetime {
        std::size_t first = SIZE_MAX;
        std::size_t last = 0;
        bool canDiscard = false;
    };
    std::vector<Lifetime> lifetimes(resources_.size());
    for (std::size_t pos = 0; pos < executionOrder_.size(); ++pos) {
        const auto& pass = passes_[executionOrder_[pos]];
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
    for (const auto id : outputs_) lifetimes[id].last = executionOrder_.size();
    auto ordered = liveTransient_;
    std::stable_sort(ordered.begin(), ordered.end(), [&](ResourceId left, ResourceId right) {
        return lifetimes[left].first < lifetimes[right].first;
    });
    TransientPlan plan;
    plan.slots.resize(resources_.size());
    plan.handoffs.resize(resources_.size(), UINT32_MAX);
    std::vector<std::size_t> ends;
    for (const auto id : ordered) {
        const auto& life = lifetimes[id];
        const auto& desc = transient_[resources_[id].transient];
        std::size_t slot = 0;
        for (; slot < ends.size(); ++slot) {
            const auto& previous = resources_[plan.owners[slot]];
            if (!splitQueues_ && life.canDiscard && ends[slot] < life.first &&
                previous.initial.aspectMask == resources_[id].initial.aspectMask &&
                desc.compatible(transient_[previous.transient])) break;
        }
        if (slot == ends.size()) {
            plan.owners.push_back(id);
            ends.push_back(life.last);
        } else {
            plan.handoffs[id] = executionOrder_[life.first];
            ends[slot] = life.last;
        }
        plan.slots[id] = slot;
    }
    return plan;
}

void RenderGraph::realizeResources(TransientResourcePool& pool, std::uint64_t submission) {
    if (!compiled_ || realized_) throw std::logic_error("Transient realization requires a fresh compiled graph");
    if (liveTransient_.empty()) return;
    std::vector<std::size_t> imageSlots(passes_.size(), 0);
    std::vector<std::size_t> bufferSlots(passes_.size(), 0);
    std::vector<TransientResourceLease> staged;
    const auto plan = planTransientSlots();
    staged.reserve(plan.owners.size());
    try {
        for (const auto id : plan.owners) {
            const auto& description = transient_[resources_[id].transient];
            staged.push_back(description.bufferSize
                ? pool.acquireBuffer(description.bufferSize, description.bufferUsage, description.hostVisible, submission)
                : pool.acquireImage(description.image, false, submission));
        }
    } catch (...) {
        for (const auto& lease : staged) pool.cancelUnsubmitted(lease);
        throw;
    }
    for (const auto id : liveTransient_) {
        auto& resource = resources_[id];
        const auto& lease = staged[plan.slots[id]];
        resource.initial.image = lease.image.image;
        resource.initialBuffer.buffer = lease.buffer.buffer;
    }
    // A new logical resource may discard the contents of its physical slot,
    // but its first write must still wait for every previous user of the slot.
    const auto synchronizeAlias = [&](auto& barrier, PassId pass, ResourceId id) {
        if (plan.handoffs[id] != pass) return;
        barrier.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    };
    for (auto& barrier : barriers_) {
        synchronizeAlias(barrier.image, barrier.pass, barrier.resource);
        barrier.image.image = image(barrier.resource);
        if (barrier.image.image != VK_NULL_HANDLE)
            passImageBarriers_[barrier.pass][imageSlots[barrier.pass]++] = barrier.image;
    }
    for (auto& barrier : bufferBarriers_) {
        synchronizeAlias(barrier.buffer, barrier.pass, barrier.resource);
        barrier.buffer.buffer = buffer(barrier.resource);
        passBufferBarriers_[barrier.pass][bufferSlots[barrier.pass]++] = barrier.buffer;
    }
    realized_ = true;
}

RenderGraph::PassId RenderGraph::addPass(std::string name, std::function<void()> record) {
    compiled_ = false;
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
    compiled_ = false;
    passes_[pass].reads.push_back(resource);
}

void RenderGraph::write(const PassId pass, const ResourceId resource) {
    std::string error;
    if (!valid(pass, resource, error)) throw std::out_of_range(error);
    compiled_ = false;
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
    compiled_ = false;
    if (isWrite) passes_[pass].writes.push_back(resource);
    else passes_[pass].reads.push_back(resource);
    passes_[pass].uses.push_back({resource, usage, isWrite});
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
    compiled_ = false;
    passes_[pass].dependencies.push_back(prerequisite);
}

RenderGraph::PassId RenderGraph::addCommandPass(std::string name,
    std::function<void(rhi::ICommandRecorder&)> record, bool parallelRecording) {
    const auto pass = addPass(std::move(name));
    passes_[pass].recordCommands = std::move(record);
    passes_[pass].parallelRecording = parallelRecording;
    return pass;
}

RenderGraph::PassId RenderGraph::addGraphicsPass(std::string name,
    rhi::RenderPassBeginDesc renderPass,
    std::function<void(rhi::ICommandRecorder&)> draws,
    std::function<void(rhi::ICommandRecorder&)> after) {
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
    passes_[pass].recordingChunks = std::move(chunks);
}

void RenderGraph::setQueue(PassId pass, RenderGraphQueue queue) {
    auto& target = passes_.at(pass);
    if (queue == RenderGraphQueue::AsyncCompute && (target.graphicsPass || !target.recordCommands))
        throw std::invalid_argument("An async compute pass requires a command recorder");
    target.queue = queue;
    compiled_ = false;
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
    if (!compiled_) throw std::logic_error("Render graph must compile before execution");
    if (!liveTransient_.empty() && !realized_)
        throw std::logic_error("Render graph transient resources must be realized before execution");
    for (const auto& barrier : barriers_)
        if (barrier.image.image != VK_NULL_HANDLE && recorder == nullptr)
            throw std::logic_error("Bound image requires command recorder");
    if (!bufferBarriers_.empty() && recorder == nullptr)
        throw std::logic_error("Bound buffer requires command recorder");
    for (const auto pass : executionOrder_)
        if (passes_[pass].recordCommands && recorder == nullptr)
            throw std::logic_error("Command pass requires command recorder");
    if (splitQueues_) {
        if (!selectQueue) throw std::logic_error("A split render graph requires a queue submission recorder");
        recordOwnership(initialRelease_, selectQueue(RenderGraphQueue::Graphics));
    }
    for (const auto pass : executionOrder_) {
        if (splitQueues_) recorder = &selectQueue(passes_[pass].queue);
        if(passBoundary)passBoundary(pass,true);
        const auto& buffers = passBufferBarriers_[pass];
        if (!buffers.empty()) recorder->bufferBarriers(buffers.data(), buffers.size());
        const auto& images = passImageBarriers_[pass];
        if (!images.empty()) recorder->imageBarriers(images.data(), images.size());
        if (passes_[pass].record) passes_[pass].record();
        if (passes_[pass].recordCommands) {
            if (!(executeRecorded && executeRecorded(pass))) {
                const bool graphics = passes_[pass].graphicsPass;
                if (graphics) recorder->beginRenderPass(passes_[pass].renderPass);
                if (useFullInlineCallback || passes_[pass].recordingChunks.empty()) passes_[pass].recordCommands(*recorder);
                else for (const auto& chunk : passes_[pass].recordingChunks) chunk(*recorder);
                if (graphics) recorder->endRenderPass();
            }
            if (passes_[pass].afterRenderPass) passes_[pass].afterRenderPass(*recorder);
        }
        if (splitQueues_) recordOwnership(releases_[pass], *recorder);
        if(passBoundary)passBoundary(pass,false);
    }
    if(splitQueues_){
        recorder=&selectQueue(RenderGraphQueue::Graphics);
        recordOwnership(finalAcquire_,*recorder);
    }
    if(!restoreLayouts_.images.empty())recordOwnership(restoreLayouts_,*recorder);
}

bool RenderGraph::compile(std::string& error, std::uint32_t graphicsFamily, std::uint32_t computeFamily) {
    if (realized_) {
        error = "A realized render graph belongs to one submission";
        return false;
    }
    compiled_ = false;
    executionOrder_.clear();
    barriers_.clear();
    bufferBarriers_.clear();
    liveTransient_.clear();
    error.clear();
    const std::size_t count = passes_.size();
    executionOrder_.reserve(count);
    std::size_t imageUses = 0;
    std::size_t bufferUses = 0;
    for (const auto& pass : passes_)
        for (const auto& use : pass.uses) {
            if (use.resource >= resources_.size()) {
                error = "Render graph resource ID out of range";
                return false;
            }
            if (isBuffer(use.resource)) ++bufferUses;
            else ++imageUses;
        }
    barriers_.reserve(imageUses);
    bufferBarriers_.reserve(bufferUses);
    std::vector<std::vector<PassId>> outgoing(count);
    std::vector<std::size_t> indegree(count, 0);
    const auto edge = [&](PassId before, PassId after) {
        if (before == after) return;
        auto& edges = outgoing[before];
        if (std::find(edges.begin(), edges.end(), after) == edges.end()) {
            edges.push_back(after);
            ++indegree[after];
        }
    };
    std::vector<PassId> writers(resources_.size(), static_cast<PassId>(count));
    std::vector<std::uint8_t> hasAnyWriter(resources_.size(), 0);
    for (const auto& pass : passes_)
        for (const ResourceId resource : pass.writes)
            hasAnyWriter[resource] = 1;
    std::vector<std::vector<PassId>> readers(resources_.size());
    const bool hasRoots = !outputs_.empty() || !sideEffects_.empty();
    std::vector<std::vector<PassId>> required(hasRoots ? count : 0);
    std::vector<bool> declared(resources_.size(), false);
    for (PassId pass = 0; pass < count; ++pass) {
        for (const auto prerequisite : passes_[pass].dependencies) {
            if (prerequisite == pass) { error = "Self dependency: " + passes_[pass].name; return false; }
            edge(prerequisite, pass);
            if (hasRoots) required[pass].push_back(prerequisite);
        }
        std::fill(declared.begin(), declared.end(), false);
        for (const auto& use : passes_[pass].uses) {
            if (declared[use.resource]) {
                error = "duplicate state declaration in pass " + passes_[pass].name
                    + ": " + resources_[use.resource].name;
                return false;
            }
            declared[use.resource] = true;
        }
        for (const ResourceId resource : passes_[pass].reads) {
            if (writers[resource] != count) {
                edge(writers[resource], pass);
                if (hasRoots) required[pass].push_back(writers[resource]);
            } else if (resources_[resource].transient != UINT32_MAX) {
                error = "Read before first write: " + resources_[resource].name + " in " + passes_[pass].name;
                return false;
            }
            if (hasAnyWriter[resource]) readers[resource].push_back(pass);
        }
        for (const ResourceId resource : passes_[pass].writes) {
            if (writers[resource] != count) {
                edge(writers[resource], pass);
                // A write may preserve some of the previous contents.
                if (hasRoots) required[pass].push_back(writers[resource]);
            }
            for (const PassId reader : readers[resource]) edge(reader, pass);
            readers[resource].clear();
            writers[resource] = pass;
        }
    }
    std::queue<PassId> ready;
    for (PassId pass = 0; pass < count; ++pass)
        if (indegree[pass] == 0) ready.push(pass);
    while (!ready.empty()) {
        const PassId pass = ready.front();
        ready.pop();
        executionOrder_.push_back(pass);
        for (const PassId next : outgoing[pass])
            if (--indegree[next] == 0) ready.push(next);
    }
    if (executionOrder_.size() != count) {
        executionOrder_.clear();
        error = "render graph contains a dependency cycle";
        return false;
    }
    if (hasRoots) {
        std::vector<PassId> roots = sideEffects_;
        for (const auto output : outputs_) {
            if (writers[output] != count) roots.push_back(writers[output]);
            else if (resources_[output].transient != UINT32_MAX) {
                executionOrder_.clear();
                error = "Missing writer for output: " + resources_[output].name;
                return false;
            }
        }
        std::vector<bool> live(count, false);
        while (!roots.empty()) {
            const auto pass = roots.back();
            roots.pop_back();
            if (live[pass]) continue;
            live[pass] = true;
            roots.insert(roots.end(), required[pass].begin(), required[pass].end());
        }
        executionOrder_.erase(std::remove_if(executionOrder_.begin(), executionOrder_.end(),
            [&](PassId pass) { return !live[pass]; }), executionOrder_.end());
    }
    if (!transient_.empty()) {
        std::vector<bool> live(resources_.size(), false);
        for (const auto pass : executionOrder_) {
            for (const auto id : passes_[pass].reads) live[id] = true;
            for (const auto id : passes_[pass].writes) live[id] = true;
        }
        for (ResourceId id = 0; id < resources_.size(); ++id)
            if (live[id] && resources_[id].transient != UINT32_MAX) liveTransient_.push_back(id);
    }

    splitQueues_ = graphicsFamily != computeFamily && graphicsFamily != VK_QUEUE_FAMILY_IGNORED
        && computeFamily != VK_QUEUE_FAMILY_IGNORED && std::any_of(executionOrder_.begin(), executionOrder_.end(),
            [&](PassId p) { return passes_[p].queue == RenderGraphQueue::AsyncCompute; });
    initialRelease_ = {};
    finalAcquire_ = {};
    restoreLayouts_ = {};
    releases_.clear();
    if (splitQueues_) releases_.resize(passes_.size());
    std::vector<PassId> lastUse(splitQueues_ ? resources_.size() : 0, UINT32_MAX);
    const auto family = [&](PassId pass) {
        return pass != UINT32_MAX && passes_[pass].queue == RenderGraphQueue::AsyncCompute ? computeFamily : graphicsFamily;
    };
    struct ResourceState {
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkAccessFlags access = 0;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };
    std::vector<ResourceState> states(resources_.size());
    const auto noReadScope=std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> bufferReadScopes(resources_.size(),noReadScope);
    for (std::size_t i = 0; i < resources_.size(); ++i) {
        const auto& initial = resources_[i].initial;
        const auto& buffer = resources_[i].initialBuffer;
        if (isBuffer(static_cast<ResourceId>(i))) {
            states[i] = {buffer.dstStageMask ? buffer.dstStageMask : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                buffer.dstAccessMask, VK_IMAGE_LAYOUT_UNDEFINED};
            continue;
        }
        states[i] = {initial.dstStageMask ? initial.dstStageMask : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            initial.dstAccessMask, initial.newLayout};
    }
    const auto stateFor = [](const RenderGraphUsage usage, const bool write) {
        ResourceState state{};
        switch (usage) {
        case RenderGraphUsage::FragmentUniform:
            state.stage=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            state.access=VK_ACCESS_UNIFORM_READ_BIT;
            break;
        case RenderGraphUsage::Present:
            state.stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            state.access = 0;
            state.layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            break;
        case RenderGraphUsage::TransferSrc:
            state.stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            state.access = VK_ACCESS_TRANSFER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            break;
        case RenderGraphUsage::TransferDst:
            state.stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            state.access = VK_ACCESS_TRANSFER_WRITE_BIT;
            state.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            break;
        case RenderGraphUsage::ColorAttachment:
            state.stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            state.access = write ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            break;
        case RenderGraphUsage::DepthAttachment:
            state.stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            state.access = write ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            break;
        case RenderGraphUsage::DepthReadAttachment:
            state.stage=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            // STORE preserves depth values but is still an attachment memory write.
            state.access=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            state.layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            break;
        case RenderGraphUsage::VertexBuffer:
            state.stage = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
            state.access = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::IndexBuffer:
            state.stage = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
            state.access = VK_ACCESS_INDEX_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::IndirectBuffer:
            state.stage = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
            state.access = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::VertexSampled:
            state.stage=VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
            state.access=VK_ACCESS_SHADER_READ_BIT;
            state.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            break;
        case RenderGraphUsage::Sampled:
            state.stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            state.access = VK_ACCESS_SHADER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            break;
        case RenderGraphUsage::ComputeSampled:
            state.stage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            state.access = VK_ACCESS_SHADER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            break;
        case RenderGraphUsage::Storage:
            state.stage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            state.access = write ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::VertexStorage:
            state.stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
            state.access = write ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::GraphicsStorage:
            state.stage=VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            state.access=write?VK_ACCESS_SHADER_WRITE_BIT:VK_ACCESS_SHADER_READ_BIT;
            state.layout=VK_IMAGE_LAYOUT_GENERAL;
            break;
        case RenderGraphUsage::FragmentStorage:
            state.stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            state.access = write ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
            state.layout = VK_IMAGE_LAYOUT_GENERAL;
            break;
        }
        return state;
    };
    for (const PassId pass : executionOrder_) {
        for (const RenderGraphUse& use : passes_[pass].uses) {
            ResourceState next = stateFor(use.usage, use.write);
            if (use.transitionBeforeLoad && use.usage == RenderGraphUsage::ColorAttachment)
                next.access |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
            if (use.transitionBeforeLoad && use.usage == RenderGraphUsage::DepthAttachment)
                next.access |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            const auto priorPass = splitQueues_ ? lastUse[use.resource] : UINT32_MAX;
            const bool transfer = splitQueues_ && family(priorPass) != family(pass);
            if (splitQueues_) lastUse[use.resource] = pass;
            if (passes_[pass].queue == RenderGraphQueue::AsyncCompute && use.usage != RenderGraphUsage::Storage
                && use.usage != RenderGraphUsage::ComputeSampled && use.usage != RenderGraphUsage::TransferSrc
                && use.usage != RenderGraphUsage::TransferDst && use.usage != RenderGraphUsage::IndirectBuffer) {
                error = "Graphics usage in async compute pass: " + passes_[pass].name;
                return false;
            }
            if (!transfer && !use.transitionBeforeLoad && use.attachmentFinalLayout != VK_IMAGE_LAYOUT_UNDEFINED&&use.usage!=RenderGraphUsage::DepthReadAttachment) {
                next.layout = use.attachmentFinalLayout;
                states[use.resource] = next;
                continue;
            }
            if ((use.usage == RenderGraphUsage::Sampled
                    || use.usage == RenderGraphUsage::ComputeSampled)
                && (resources_[use.resource].initial.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT))
                next.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            const ResourceState previous = states[use.resource];
            if (isBuffer(use.resource)) {
                auto& scope=bufferReadScopes[use.resource];
                if(!transfer&&!use.write&&scope!=noReadScope){
                    // Publish the producer's writes to every consumer stage
                    // at the barrier preceding this complete read streak.
                    auto& first=bufferBarriers_[scope].buffer;
                    first.dstStageMask|=next.stage;first.dstAccessMask|=next.access;
                    states[use.resource].stage|=next.stage;
                    states[use.resource].access|=next.access;
                    continue;
                }
                RenderGraphBufferBarrier barrier{};
                barrier.pass = pass;
                barrier.resource = use.resource;
                barrier.buffer = resources_[use.resource].initialBuffer;
                barrier.buffer.srcStageMask = previous.stage;
                barrier.buffer.srcAccessMask = previous.access;
                barrier.buffer.dstStageMask = next.stage;
                barrier.buffer.dstAccessMask = next.access;
                scope=use.write?noReadScope:bufferBarriers_.size();
                if (transfer) {
                    // Queue submission makes flushed host writes available to the device.
                    // Vulkan excludes HOST from queue-family ownership barriers.
                    if (barrier.buffer.srcStageMask & VK_PIPELINE_STAGE_HOST_BIT) {
                        barrier.buffer.srcStageMask &= ~VK_PIPELINE_STAGE_HOST_BIT;
                        barrier.buffer.srcAccessMask &= ~(VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_HOST_READ_BIT);
                        if (!barrier.buffer.srcStageMask) barrier.buffer.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
                    }
                    const auto pair = rhi::splitQueueOwnership(barrier.buffer, {family(priorPass), family(pass)});
                    auto& release = priorPass == UINT32_MAX ? initialRelease_ : releases_[priorPass];
                    release.buffers.push_back({pass, use.resource, pair.release});
                    barrier.buffer = pair.acquire;
                }
                bufferBarriers_.push_back(barrier);
                states[use.resource] = next;
                continue;
            }
            RenderGraphBarrier barrier{};
            barrier.pass = pass;
            barrier.resource = use.resource;
            barrier.image = resources_[use.resource].initial;
            barrier.image.oldLayout = previous.layout;
            barrier.image.newLayout = next.layout;
            barrier.image.srcStageMask = previous.stage;
            barrier.image.srcAccessMask = previous.access;
            barrier.image.dstStageMask = next.stage;
            barrier.image.dstAccessMask = next.access;
            if (transfer) {
                const auto pair = rhi::splitQueueOwnership(barrier.image, {family(priorPass), family(pass)});
                auto& release = priorPass == UINT32_MAX ? initialRelease_ : releases_[priorPass];
                release.images.push_back({pass, use.resource, pair.release});
                barrier.image = pair.acquire;
            }
            barriers_.push_back(barrier);
            states[use.resource] = next;
            if(use.attachmentFinalLayout!=VK_IMAGE_LAYOUT_UNDEFINED)states[use.resource].layout=use.attachmentFinalLayout;
        }
    }
    // The frame fence joins both queues. Return persistent imports and reusable pool
    // allocations to the graphics family before the next frame borrows them.
    for (ResourceId id = 0; id < lastUse.size(); ++id) {
        const auto pass = lastUse[id];
        if (family(pass) != computeFamily) continue;
        const auto& state = states[id];
        const auto complete = [&](auto barrier) {
            barrier.srcStageMask = state.stage;
            barrier.srcAccessMask = state.access;
            barrier.dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            return rhi::splitQueueOwnership(barrier, {computeFamily, graphicsFamily});
        };
        if (isBuffer(id)) {
            const auto pair = complete(resources_[id].initialBuffer);
            releases_[pass].buffers.push_back({pass, id, pair.release});
            finalAcquire_.buffers.push_back({pass, id, pair.acquire});
        } else {
            auto barrier = resources_[id].initial;
            barrier.oldLayout = barrier.newLayout = state.layout;
            const auto pair = complete(barrier);
            releases_[pass].images.push_back({pass, id, pair.release});
            finalAcquire_.images.push_back({pass, id, pair.acquire});
        }
    }
    for(ResourceId id=0;id<resources_.size();++id){
        const auto& resource=resources_[id];
        if(!resource.restoreImportLayout || states[id].layout==resource.initial.newLayout)continue;
        auto barrier=resource.initial;
        barrier.oldLayout=states[id].layout;
        barrier.newLayout=resource.initial.newLayout;
        barrier.srcStageMask=barrier.dstStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask=barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        restoreLayouts_.images.push_back({UINT32_MAX,id,barrier});
    }
    passImageBarriers_.assign(passes_.size(), {});
    passBufferBarriers_.assign(passes_.size(), {});
    for (const auto& barrier : barriers_)
        if (barrier.image.image != VK_NULL_HANDLE || resources_[barrier.resource].transient != UINT32_MAX)
            passImageBarriers_[barrier.pass].push_back(barrier.image);
    for (const auto& barrier : bufferBarriers_)
        passBufferBarriers_[barrier.pass].push_back(barrier.buffer);
    compiled_ = true;
    return true;
}

}  // namespace azurerender
