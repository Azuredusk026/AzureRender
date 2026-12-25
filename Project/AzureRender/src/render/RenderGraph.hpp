#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "rhi/Rhi.hpp"
#include "rhi/LocalReadDependency.hpp"

namespace azurerender {

class TransientResourcePool;
struct RenderGraphSnapshot;
inline constexpr const char* kCameraOpaqueColorResource = "character-opaque-color";

struct RenderGraphResource {
    std::string name;
    rhi::ImageBarrierDesc initial{};
    rhi::BufferBarrierDesc initialBuffer{};
    std::uint32_t transient = UINT32_MAX;
    VkImageView view = VK_NULL_HANDLE;
    bool restoreImportLayout = false;
    // Opt-in owner continuity for a persistent sampled depth image.
    std::uint64_t previousDepthSubmission = 0;
};

enum class RenderGraphUsage { Sampled, VertexSampled, ComputeSampled, ColorAttachment, DepthAttachment, Storage, VertexStorage, FragmentStorage, GraphicsStorage, TransferSrc, TransferDst, Present, VertexBuffer, IndexBuffer, IndirectBuffer, DepthReadAttachment, FragmentUniform, LocalReadInput };

using PassGroupId = std::uint32_t;
enum class PassGroupMode { SeparatePasses, SubpassGroup, DynamicLocalReadGroup };

struct RenderGraphGroup {
    struct Handoff {
        std::uint32_t from, to;
        rhi::LocalReadSync sync;
        VkSubpassDependency dependency;
        std::vector<rhi::LocalReadInput> inputs;
    };
    PassGroupId id;
    std::string name;
    PassGroupMode mode;
    std::vector<std::uint32_t> members;
    std::vector<Handoff> handoffs;
};

struct RenderGraphUse {
    std::uint32_t resource = 0;
    RenderGraphUsage usage = RenderGraphUsage::Sampled;
    bool write = false;
    VkImageLayout attachmentFinalLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool transitionBeforeLoad = false;
};

enum class RenderGraphQueue { Graphics, AsyncCompute };

struct RenderGraphPass {
    std::string name;
    std::vector<std::uint32_t> reads;
    std::vector<std::uint32_t> writes;
    std::vector<RenderGraphUse> uses;
    std::vector<std::uint32_t> dependencies;
    std::function<void()> record;
    std::function<void(rhi::ICommandRecorder&)> recordCommands;
    bool parallelRecording = false;
    rhi::RenderPassBeginDesc renderPass;
    bool graphicsPass = false;
    RenderGraphQueue queue = RenderGraphQueue::Graphics;
    std::vector<std::function<void(rhi::ICommandRecorder&)>> recordingChunks;
    std::function<void(rhi::ICommandRecorder&)> afterRenderPass;
    PassGroupId groupId = UINT32_MAX;
    std::uint32_t subpassIndex = UINT32_MAX;
    using GroupCommand = std::function<void(rhi::ICommandRecorder&, const RenderGraphGroup&, std::uint32_t)>;
    GroupCommand recordMember;
};

struct RenderGraphBarrier {
    std::uint32_t pass = 0;
    std::uint32_t resource = 0;
    rhi::ImageBarrierDesc image{};
};

struct RenderGraphBufferBarrier {
    std::uint32_t pass = 0;
    std::uint32_t resource = 0;
    rhi::BufferBarrierDesc buffer{};
};

class RenderGraph final {
public:
    using ResourceId = std::uint32_t;
    using PassId = std::uint32_t;

    ResourceId addResource(std::string name);
    ResourceId importBuffer(std::string name, const rhi::BufferBarrierDesc& initial);
    ResourceId importImage(std::string name, const rhi::ImageBarrierDesc& initial, VkImageView view = VK_NULL_HANDLE, bool restoreLayout = false);
    VkImageView imageView(ResourceId id) const { return resources_.at(id).view; }
    ResourceId createTransientImage(std::string name, const VkImageCreateInfo& description,
                                   VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);
    ResourceId createTransientBuffer(std::string name, VkDeviceSize size,
                                    VkBufferUsageFlags usage, bool hostVisible = false);
    [[nodiscard]] bool needsResourceRealization() const noexcept {
        return plan_.phase == Phase::Compiled && !plan_.liveTransient.empty();
    }
    void markOutput(ResourceId resource);
    void markSideEffect(PassId pass);
    // Construct one graph per submission. The pool owns the leases until the
    // submission fence has completed. Imported resources stay caller-owned.
    void realizeResources(TransientResourcePool& pool, std::uint64_t submission);
    [[nodiscard]] VkImage image(ResourceId resource) const { return resources_.at(resource).initial.image; }
    void offerDepthHistory(ResourceId id, std::uint64_t submission) {
        auto& resource = resources_.at(id);
        beginEdit();
        resource.previousDepthSubmission = submission;
    }
    // Only the owning producer can attest to the contents. Reject an already
    // consumed image or any importer that supplied its own initial state.
    bool retainDepthHistory(ResourceId id, VkImage image, std::uint64_t submission) {
        auto& resource = resources_.at(id);
        auto& state = resource.initial;
        if (plan_.phase != Phase::Declaring || !submission || submission != resource.previousDepthSubmission ||
            !image || image != state.image || resource.transient != UINT32_MAX ||
            state.newLayout != VK_IMAGE_LAYOUT_UNDEFINED || (state.aspectMask != VK_IMAGE_ASPECT_DEPTH_BIT &&
             state.aspectMask != (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)))
            return false;
        for (const auto& pass : passes_) {
            // Import IDs are not unique image identities.
            for (auto read : pass.reads) if (resources_.at(read).initial.image == image) return false;
            for (auto write : pass.writes) if (resources_.at(write).initial.image == image) return false;
        }
        state.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        state.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        return true;
    }

    [[nodiscard]] VkBuffer buffer(ResourceId resource) const { return resources_.at(resource).initialBuffer.buffer; }
    PassId addPass(std::string name, std::function<void()> record = {});
    PassId addCommandPass(std::string name,
        std::function<void(rhi::ICommandRecorder&)> record,
        bool parallelRecording = false);
    // Group callbacks record inline on one primary. They open, advance and
    // close the backend scope using the compiled handoffs supplied at execution.
    PassGroupId addPassGroup(std::string name, PassGroupMode mode, bool dynamicLocalReadEnabled = false);
    PassId addGroupPass(PassGroupId group, std::string name, RenderGraphPass::GroupCommand record);
    PassId addGraphicsPass(std::string name, rhi::RenderPassBeginDesc renderPass,
        std::function<void(rhi::ICommandRecorder&)> draws,
        std::function<void(rhi::ICommandRecorder&)> after = {});
    void setQueue(PassId pass, RenderGraphQueue queue);
    [[nodiscard]] bool usesComputeQueue() const noexcept { return plan_.splitQueues; }
    void setRecordingChunks(PassId pass,
        std::vector<std::function<void(rhi::ICommandRecorder&)>> chunks);
    void dependsOn(PassId pass, PassId prerequisite);
    // The recording owner executes one graph at a time. Callbacks may inspect
    // the graph but cannot edit, compile or recursively execute that instance.
    void execute(rhi::ICommandRecorder* recorder = nullptr,
        const std::function<bool(PassId)>& executeRecorded = {},
        bool useFullInlineCallback = false,
        const std::function<void(PassId, bool)>& passBoundary = {},
        const std::function<rhi::ICommandRecorder&(RenderGraphQueue)>& selectQueue = {}) const;
    void read(PassId pass, ResourceId resource);
    void write(PassId pass, ResourceId resource);
    void attachment(PassId pass, ResourceId resource, RenderGraphUsage usage, VkImageLayout finalLayout, bool transitionBeforeLoad = false);
    void use(PassId pass, ResourceId resource, RenderGraphUsage usage, bool write);

    // Edits discard a compiled plan. A realized graph is sealed for its submission.
    // An unsuccessful compilation exposes no partially computed order or barriers.
    [[nodiscard]] bool compile(std::string& error, std::uint32_t graphicsFamily = VK_QUEUE_FAMILY_IGNORED,
                               std::uint32_t computeFamily = VK_QUEUE_FAMILY_IGNORED);
    // Include render/graph/RenderGraphSnapshot.hpp to inspect a compiled graph.
    // No callbacks, handles or references outlive the graph through this value.
    [[nodiscard]] RenderGraphSnapshot snapshot() const;
    [[nodiscard]] const std::vector<PassId>& executionOrder() const noexcept {
        return plan_.order;
    }
    [[nodiscard]] const std::vector<RenderGraphResource>& resources() const noexcept {
        return resources_;
    }
    [[nodiscard]] const std::vector<RenderGraphPass>& passes() const noexcept {
        return passes_;
    }
    [[nodiscard]] const std::vector<RenderGraphBarrier>& barriers() const noexcept {
        return plan_.imageBarriers;
    }

    [[nodiscard]] const std::vector<RenderGraphBufferBarrier>& bufferBarriers() const noexcept {
        return plan_.bufferBarriers;
    }
private:
    struct TransientDescription {
        bool compatible(const TransientDescription& other) const;
        VkImageCreateInfo image{};
        VkDeviceSize bufferSize = 0;
        VkBufferUsageFlags bufferUsage = 0;
        bool hostVisible = false;
    };
    struct TransientPlan {
        std::vector<ResourceId> owners;
        std::vector<std::size_t> slots;
        std::vector<PassId> handoffs;
    };
    struct Lifetime {
        std::size_t first = SIZE_MAX;
        std::size_t last = 0;
        bool canDiscard = false;
        bool retained = false;
    };
    struct OwnershipBatch {
        std::vector<RenderGraphBarrier> images;
        std::vector<RenderGraphBufferBarrier> buffers;
    };
    enum class Phase { Declaring, Compiled, Realized };
    // Publish the order, resources and synchronization as one unit.
    struct ExecutionPlan {
        Phase phase = Phase::Declaring;
        bool splitQueues = false;
        std::vector<PassId> order;
        std::vector<RenderGraphGroup> groups;
        std::vector<ResourceId> liveTransient;
        std::vector<RenderGraphBarrier> imageBarriers;
        std::vector<RenderGraphBufferBarrier> bufferBarriers;
        std::vector<std::vector<rhi::ImageBarrierDesc>> passImageBarriers;
        std::vector<std::vector<rhi::BufferBarrierDesc>> passBufferBarriers;
        OwnershipBatch initialRelease, finalAcquire, restoreLayouts;
        std::vector<OwnershipBatch> releases;
    };
    void beginEdit();
    std::vector<Lifetime> measureLifetimes() const;
    TransientPlan planTransientSlots(const std::vector<Lifetime>& lifetimes) const;
    bool buildSchedule(std::vector<PassId>& order, std::string& error) const;
    bool compileGroups(ExecutionPlan& plan, std::string& error) const;
    bool buildSynchronization(ExecutionPlan& plan, std::string& error,
                              std::uint32_t graphicsFamily, std::uint32_t computeFamily) const;
    void describeDependencies(RenderGraphSnapshot&) const;
    ResourceId addTransient(std::string name, const TransientDescription& description);
    bool isBuffer(ResourceId resource) const;
    void recordOwnership(const OwnershipBatch&, rhi::ICommandRecorder&) const;
    bool valid(PassId pass, ResourceId resource, std::string& error) const;

    std::vector<RenderGraphResource> resources_;
    std::vector<RenderGraphPass> passes_;
    struct GroupDeclaration {
        std::string name;
        PassGroupMode mode;
        bool dynamicLocalReadEnabled;
        std::vector<PassId> members;
    };
    std::vector<GroupDeclaration> groups_;
    std::vector<TransientDescription> transient_;
    std::vector<ResourceId> outputs_;
    std::vector<PassId> sideEffects_;
    ExecutionPlan plan_;
    mutable bool executing_ = false;
};

}  // namespace azurerender
