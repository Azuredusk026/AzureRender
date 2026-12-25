#include "render/RenderGraph.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace azurerender {

PassGroupId RenderGraph::addPassGroup(std::string name, PassGroupMode mode, bool dynamicLocalReadEnabled) {
    if (name.empty()) throw std::invalid_argument("Pass groups require a name");
    beginEdit();
    groups_.push_back({std::move(name), mode, dynamicLocalReadEnabled, {}});
    return static_cast<PassGroupId>(groups_.size() - 1);
}

RenderGraph::PassId RenderGraph::addGroupPass(PassGroupId group, std::string name,
                                              RenderGraphPass::GroupCommand record) {
    if (!record) throw std::invalid_argument("A group member requires an inline recorder");
    auto& members = groups_.at(group).members;
    const auto id = addPass(std::move(name));
    try {
        members.push_back(id);
    } catch (...) {
        passes_.pop_back();
        throw;
    }
    auto& pass = passes_[id];
    pass.groupId = group;
    pass.subpassIndex = static_cast<std::uint32_t>(members.size() - 1);
    pass.recordMember = std::move(record);
    return id;
}

bool RenderGraph::compileGroups(ExecutionPlan& plan, std::string& error) const {
    using Sync = rhi::LocalReadSync;
    using Usage = RenderGraphUsage;
    plan.groups.reserve(groups_.size());
    for (PassGroupId id = 0; id < groups_.size(); ++id) {
        const auto& source = groups_[id];
        const auto reject = [&](const std::string& reason) {
            error = "Pass group " + source.name + ": " + reason;
            return false;
        };
        if (source.members.size() < 2) return reject("at least two members are required");
        Sync sync;
        switch (source.mode) {
        case PassGroupMode::SeparatePasses: sync = Sync::ExternalBarrier; break;
        case PassGroupMode::SubpassGroup: sync = Sync::SubpassDependency; break;
        case PassGroupMode::DynamicLocalReadGroup:
            if (!source.dynamicLocalReadEnabled) return reject("dynamicRenderingLocalRead is unavailable");
            sync = Sync::LocalReadByRegion;
            break;
        default: return reject("unknown compilation mode");
        }
        plan.groups.push_back({id, source.name, source.mode, source.members, {}});
        auto& group = plan.groups.back();
        const bool fused = sync != Sync::ExternalBarrier;
        std::uint32_t colorBase = 0;
        for (unsigned index = 0; index < source.members.size(); ++index) {
            const auto pass = source.members[index];
            const auto& member = passes_[pass];
            if (member.queue != RenderGraphQueue::Graphics) return reject("only the graphics queue is supported");
            if (index) group.handoffs.push_back({source.members[index-1], pass, sync,
                rhi::localReadDependency(sync, index-1, index), {}});
            for (const auto& use : member.uses) {
                if (use.usage != Usage::LocalReadInput) {
                    // A fused scope cannot issue arbitrary pipeline barriers between
                    // members. Fresh outputs transition at the backend's scope boundary.
                    if (index && fused && (use.usage != Usage::ColorAttachment || !use.write ||
                        use.transitionBeforeLoad || use.attachmentFinalLayout == VK_IMAGE_LAYOUT_UNDEFINED ||
                        isBuffer(use.resource) || resources_[use.resource].initial.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT ||
                        (!image(use.resource) && resources_[use.resource].transient == UINT32_MAX)))
                        return reject("fused members require local inputs or color attachments with a final layout");
                    continue;
                }
                if (!index || use.write || isBuffer(use.resource)) return reject("invalid local input in " + member.name);
                const auto& resource = resources_[use.resource];
                if ((!resource.initial.image && resource.transient == UINT32_MAX) ||
                    resource.initial.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT ||
                    resource.initial.mipLevels != 1 || resource.initial.layerCount != 1)
                    return reject("local input must be a single color subresource: " + resource.name);
                if (resource.transient != UINT32_MAX) {
                    const auto& desc = transient_[resource.transient].image;
                    const auto required = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                        (fused ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : VK_IMAGE_USAGE_SAMPLED_BIT);
                    if ((desc.usage & required) != required || desc.samples != VK_SAMPLE_COUNT_1_BIT)
                        return reject("incompatible transient local input: " + resource.name);
                }
                auto& handoff = group.handoffs.back();
                const auto& producer = passes_[handoff.from];
                auto location = colorBase;
                for (const auto& output : producer.uses) {
                    if (!output.write || output.usage != Usage::ColorAttachment) continue;
                    if (output.resource == use.resource) {
                        if (!fused && output.attachmentFinalLayout != VK_IMAGE_LAYOUT_UNDEFINED &&
                            output.attachmentFinalLayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
                            return reject("separate producers leave local inputs in color attachment layout");
                        handoff.inputs.push_back({use.resource, location,
                            static_cast<std::uint32_t>(handoff.inputs.size())});
                        break;
                    }
                    ++location;
                }
                if (handoff.inputs.empty() || handoff.inputs.back().resource != use.resource)
                    return reject("missing adjacent color producer for " + resource.name);
            }
            if (!index) continue;
            if (group.handoffs.back().inputs.empty()) return reject("missing local dependency for " + member.name);
            if (sync == Sync::LocalReadByRegion)
                for (const auto& use : passes_[source.members[index-1]].uses)
                    if (use.usage == Usage::ColorAttachment && use.write) ++colorBase;
        }
    }
    return true;
}

} // namespace azurerender
