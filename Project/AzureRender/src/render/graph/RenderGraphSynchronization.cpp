#include "render/RenderGraph.hpp"
#include "rhi/QueueOwnership.hpp"

#include <algorithm>
#include <limits>

namespace azurerender {
namespace {
struct ResourceState {
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkAccessFlags access = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

ResourceState stateFor(RenderGraphUsage usage, bool write) {
    ResourceState state{};
    switch (usage) {
    case RenderGraphUsage::FragmentUniform:
        state.stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.access = VK_ACCESS_UNIFORM_READ_BIT;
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
        state.access =
            write ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        state.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        break;
    case RenderGraphUsage::DepthReadAttachment:
        state.stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        // STORE preserves depth values but is still an attachment memory write.
        state.access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        state.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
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
        state.stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        state.access = VK_ACCESS_SHADER_READ_BIT;
        state.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        break;
    case RenderGraphUsage::LocalReadInput: // Separate passes sample the previous color attachment.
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
        state.stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.access = write ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
        state.layout = VK_IMAGE_LAYOUT_GENERAL;
        break;
    case RenderGraphUsage::FragmentStorage:
        state.stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.access = write ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
        state.layout = VK_IMAGE_LAYOUT_GENERAL;
        break;
    }
    return state;
}
} // namespace

bool RenderGraph::buildSynchronization(ExecutionPlan& plan, std::string& error,
                                       std::uint32_t graphicsFamily, std::uint32_t computeFamily) const {
    std::size_t imageUses = 0, bufferUses = 0;
    for (const auto id : plan.order) {
        for (const auto& use : passes_[id].uses) {
            if (isBuffer(use.resource))
                ++bufferUses;
            else
                ++imageUses;
        }
    }
    plan.imageBarriers.reserve(imageUses);
    plan.bufferBarriers.reserve(bufferUses);
    plan.splitQueues = graphicsFamily != computeFamily && graphicsFamily != VK_QUEUE_FAMILY_IGNORED &&
                       computeFamily != VK_QUEUE_FAMILY_IGNORED &&
                       std::any_of(plan.order.begin(), plan.order.end(),
                                   [&](PassId p) { return passes_[p].queue == RenderGraphQueue::AsyncCompute; });
    if (plan.splitQueues) plan.releases.resize(passes_.size());
    std::vector<PassId> lastUse(plan.splitQueues ? resources_.size() : 0, UINT32_MAX);
    const auto family = [&](PassId pass) {
        return pass != UINT32_MAX && passes_[pass].queue == RenderGraphQueue::AsyncCompute ? computeFamily
                                                                                           : graphicsFamily;
    };
    std::vector<ResourceState> states(resources_.size());
    const auto noReadScope = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> bufferReadScopes(resources_.size(), noReadScope);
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
    for (const PassId pass : plan.order) {
        const auto& node = passes_[pass];
        const auto* group = node.groupId == UINT32_MAX ? nullptr : &plan.groups[node.groupId];
        const bool fused = group && group->mode != PassGroupMode::SeparatePasses;
        for (const RenderGraphUse& use : passes_[pass].uses) {
            ResourceState next = stateFor(use.usage, use.write);
            if (use.transitionBeforeLoad && use.usage == RenderGraphUsage::ColorAttachment)
                next.access |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
            if (use.transitionBeforeLoad && use.usage == RenderGraphUsage::DepthAttachment)
                next.access |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            const auto priorPass = plan.splitQueues ? lastUse[use.resource] : UINT32_MAX;
            const bool transfer = plan.splitQueues && family(priorPass) != family(pass);
            // Ownership transfers cannot occur in a render pass instance.
            if (plan.splitQueues) lastUse[use.resource] = fused ? group->members.back() : pass;
            if (fused && node.subpassIndex && transfer) {
                error = "Cannot acquire a queue resource inside a fused group: " + node.name;
                return false;
            }
            if (fused && use.usage == RenderGraphUsage::LocalReadInput) {
                // The backend performs the dependency and final layout transition
                // within the scope. Keep producer writes visible to later users.
                auto& state = states[use.resource];
                state.stage |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
                state.access |= VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
                continue;
            }
            if (fused && group->mode == PassGroupMode::DynamicLocalReadGroup &&
                use.usage == RenderGraphUsage::ColorAttachment && node.subpassIndex < group->handoffs.size()) {
                const auto& inputs = group->handoffs[node.subpassIndex].inputs;
                if (std::any_of(inputs.begin(), inputs.end(), [&](const auto& i) { return i.resource == use.resource; }))
                    next.layout = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
            }
            if (passes_[pass].queue == RenderGraphQueue::AsyncCompute && use.usage != RenderGraphUsage::Storage &&
                use.usage != RenderGraphUsage::ComputeSampled && use.usage != RenderGraphUsage::TransferSrc &&
                use.usage != RenderGraphUsage::TransferDst && use.usage != RenderGraphUsage::IndirectBuffer) {
                error = "Graphics usage in async compute pass: " + passes_[pass].name;
                return false;
            }
            if (!transfer && !use.transitionBeforeLoad &&
                use.attachmentFinalLayout != VK_IMAGE_LAYOUT_UNDEFINED &&
                use.usage != RenderGraphUsage::DepthReadAttachment) {
                next.layout = use.attachmentFinalLayout;
                states[use.resource] = next;
                continue;
            }
            if ((use.usage == RenderGraphUsage::Sampled || use.usage == RenderGraphUsage::ComputeSampled) &&
                (resources_[use.resource].initial.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT))
                next.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            const ResourceState previous = states[use.resource];
            if (isBuffer(use.resource)) {
                auto& scope = bufferReadScopes[use.resource];
                if (!transfer && !use.write && scope != noReadScope) {
                    // Publish the producer's writes to every consumer stage
                    // at the barrier preceding this complete read streak.
                    auto& first = plan.bufferBarriers[scope].buffer;
                    first.dstStageMask |= next.stage;
                    first.dstAccessMask |= next.access;
                    states[use.resource].stage |= next.stage;
                    states[use.resource].access |= next.access;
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
                scope = use.write ? noReadScope : plan.bufferBarriers.size();
                if (transfer) {
                    // Queue submission makes flushed host writes available to the device.
                    // Vulkan excludes HOST from queue-family ownership barriers.
                    if (barrier.buffer.srcStageMask & VK_PIPELINE_STAGE_HOST_BIT) {
                        barrier.buffer.srcStageMask &= ~VK_PIPELINE_STAGE_HOST_BIT;
                        barrier.buffer.srcAccessMask &= ~(VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_HOST_READ_BIT);
                        if (!barrier.buffer.srcStageMask)
                            barrier.buffer.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
                    }
                    const auto pair = rhi::splitQueueOwnership(barrier.buffer, {family(priorPass), family(pass)});
                    auto& release = priorPass == UINT32_MAX ? plan.initialRelease : plan.releases[priorPass];
                    release.buffers.push_back({pass, use.resource, pair.release});
                    barrier.buffer = pair.acquire;
                }
                plan.bufferBarriers.push_back(barrier);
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
                auto& release = priorPass == UINT32_MAX ? plan.initialRelease : plan.releases[priorPass];
                release.images.push_back({pass, use.resource, pair.release});
                barrier.image = pair.acquire;
            }
            plan.imageBarriers.push_back(barrier);
            states[use.resource] = next;
            if (use.attachmentFinalLayout != VK_IMAGE_LAYOUT_UNDEFINED)
                states[use.resource].layout = use.attachmentFinalLayout;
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
            plan.releases[pass].buffers.push_back({pass, id, pair.release});
            plan.finalAcquire.buffers.push_back({pass, id, pair.acquire});
        } else {
            auto barrier = resources_[id].initial;
            barrier.oldLayout = barrier.newLayout = state.layout;
            const auto pair = complete(barrier);
            plan.releases[pass].images.push_back({pass, id, pair.release});
            plan.finalAcquire.images.push_back({pass, id, pair.acquire});
        }
    }
    for (ResourceId id = 0; id < resources_.size(); ++id) {
        const auto& resource = resources_[id];
        if (!resource.restoreImportLayout || states[id].layout == resource.initial.newLayout) continue;
        auto barrier = resource.initial;
        barrier.oldLayout = states[id].layout;
        barrier.newLayout = resource.initial.newLayout;
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        plan.restoreLayouts.images.push_back({UINT32_MAX, id, barrier});
    }
    plan.passImageBarriers.assign(passes_.size(), {});
    plan.passBufferBarriers.assign(passes_.size(), {});
    for (const auto& barrier : plan.imageBarriers)
        if (barrier.image.image != VK_NULL_HANDLE || resources_[barrier.resource].transient != UINT32_MAX)
            plan.passImageBarriers[barrier.pass].push_back(barrier.image);
    for (const auto& barrier : plan.bufferBarriers)
        plan.passBufferBarriers[barrier.pass].push_back(barrier.buffer);

    return true;
}

} // namespace azurerender
