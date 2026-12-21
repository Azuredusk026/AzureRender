#pragma once
#include "render/RenderGraph.hpp"
#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
namespace azurerender {
struct SceneSampleAttachments;
struct SceneSamplePass;
enum class SceneSecondaryResolve : std::uint32_t { Average, Minimum, MinimumDepthSample };
// Attachment order: HDR color, depth, secondary color, optional display mask. Destination images and
// views are borrowed. Retire GPU work before replacement; destinations outlive us.
struct SceneMultisampleDestination {
    std::array<VkImage,4> images{};
    std::array<VkImageView,4> views{};
};
class SceneMultisampling final {
public:
    static constexpr VkSampleCountFlagBits kSamples=VK_SAMPLE_COUNT_4_BIT;
    static constexpr std::uint64_t kMaximumBytes=512ULL*1024*1024;
    // A lease spans a size-only rebuild after retirement. It keeps no images,
    // framebuffers or descriptors alive and must not outlive the RHI.
    using SourcePassLease = std::shared_ptr<const SceneSamplePass>;
    SceneMultisampling(rhi::IRhi&,rhi::IGpuAllocator&,VkExtent2D,VkFormat depth,VkFormat secondary,
        SceneSecondaryResolve,std::uint32_t sourceSlots,std::vector<SceneMultisampleDestination>,const std::string& shaderDirectory,
        bool packSnapshotReceivers=false,VkSampleCountFlagBits samples=kSamples,
        std::shared_ptr<SceneSampleAttachments> reuse = {}, SourcePassLease previousPass = {});
    VkSampleCountFlagBits samples() const noexcept{return samples_;}
    const std::shared_ptr<const rhi::RenderPassDesc>& sourceDescription() const noexcept;
    SourcePassLease sourcePassLease() const noexcept { return sourcePass_; }
    VkImageView depthAttachmentView(std::uint32_t slot) const {
        const auto& source=sources_.at(slot);
        return source.depthStencil?source.depthStencil:source.views[1];
    }
    ~SceneMultisampling();
    SceneMultisampling(const SceneMultisampling&)=delete;
    SceneMultisampling& operator=(const SceneMultisampling&)=delete;
    VkRenderPass renderPass() const noexcept;
    VkFramebuffer framebuffer(std::uint32_t slot) const{return sources_.at(slot).framebuffer;}
    VkImage sourceImage(std::uint32_t slot,std::uint32_t attachment) const {
        if(attachment>=attachmentCount_)throw std::out_of_range("Multisample source attachment index");
        return sources_.at(slot).images.at(attachment);
    }
    // Borrowed source view; source slots share this owner's GPU retirement boundary.
    VkImageView sourceView(std::uint32_t slot,std::uint32_t attachment) const {
        if(attachment>=attachmentCount_)throw std::out_of_range("Multisample source view index");
        return sources_.at(slot).views.at(attachment);
    }
    std::uint64_t allocatedByteSize() const noexcept{return allocatedBytes_;}
    std::uint64_t byteSize() const noexcept{return bytes_;}
    // The primary view can lend color and depth to an earlier fully resolved
    // snapshot in the same frame slot. The receiver attachment remains private.
    std::weak_ptr<SceneSampleAttachments> snapshotAttachments() const noexcept {
        if (secondaryResolve_ != SceneSecondaryResolve::Average) return {};
        return pair_;
    }
    bool reusesPrimaryAttachments() const noexcept { return reused_; }
    std::uint64_t reusedByteSize() const noexcept;
    std::array<RenderGraph::ResourceId, 3> importSources(
        RenderGraph&, std::uint32_t slot, const std::string&,
        std::optional<std::array<RenderGraph::ResourceId, 2>> primary = std::nullopt) const;
    bool hasDisplayMask() const noexcept{return attachmentCount_==4;}
    RenderGraph::ResourceId importDisplayMaskSource(RenderGraph&,std::uint32_t slot,const std::string&) const;
    // Caller supplies source attachment-write to fragment-read synchronization.
    void recordResolve(rhi::ICommandRecorder&,std::uint32_t slot,std::uint32_t destination) const;
    void schedule(RenderGraph&,std::uint32_t slot,std::uint32_t destination,
        std::array<RenderGraph::ResourceId,3> sources,std::array<RenderGraph::ResourceId,3> outputs,const std::string&,
        std::optional<std::array<RenderGraph::ResourceId,2>> displayMask=std::nullopt) const;
private:
    struct Source {
        std::array<VkImage, 4> images{};
        std::array<rhi::GpuImage, 2> extras{};
        std::array<VkImageView, 4> views{};
        VkFramebuffer framebuffer{};
        VkImageView depthStencil{};
    };
    std::shared_ptr<SceneSampleAttachments> pair_;
    bool reused_ = false;
    VkSampleCountFlagBits samples_=kSamples;
    SourcePassLease sourcePass_;
    std::uint32_t attachmentCount_=3;
    rhi::IRhi& rhi_;rhi::IGpuAllocator& allocator_;VkExtent2D extent_{};SceneSecondaryResolve secondaryResolve_{};
    bool packSnapshotReceivers_=false;
    std::vector<Source> sources_;std::vector<SceneMultisampleDestination> destinations_;
    std::vector<VkFramebuffer> outputs_;std::vector<VkDescriptorSet> sets_;
    VkRenderPass resolvePass_{};VkSampler sampler_{};VkDescriptorSetLayout descriptors_{};
    VkDescriptorPool pool_{};VkPipelineLayout layout_{};VkPipeline pipeline_{};std::uint64_t bytes_=0,allocatedBytes_=0;
    void recordResolveDraw(rhi::ICommandRecorder&,std::uint32_t slot) const;
    void reset() noexcept;
};
}
