#pragma once
#include "render/RenderViewService.hpp"
#include "render/ColorGradingLutGpu.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include "render/SubmissionRetirement.hpp"
namespace azurerender {
// Owned LDR resolve resources, separate from scene and temporal attachments.
class RenderViewOutput final {
public:
    RenderViewOutput(const RenderContext&,VkImageView hdr,VkSampler sampler,ViewColorTransfer,VkImageView displayMask=VK_NULL_HANDLE,std::array<VkImageView,2> displayHistory={});
    ~RenderViewOutput();
    RenderGraph::ResourceId schedule(RenderGraph&,RenderGraph::ResourceId hdr,const std::string& name,
        bool temporalReady=false,RenderGraph::ResourceId displayMask=UINT32_MAX,unsigned displayHistorySelector=0);
    int spatialMode(bool temporalReady) const;
    struct ResolveProgram {
        rhi::IRhi& backend;
        VkPipeline handle{};
        explicit ResolveProgram(rhi::IRhi& backend) : backend(backend) {}
        ResolveProgram(const ResolveProgram&) = delete;
        ~ResolveProgram() { if (handle) backend.destroyPipeline(handle); }
    };
    std::unique_ptr<ResolveProgram> buildResolve(const std::filesystem::path&) const;
    void publishResolve(std::unique_ptr<ResolveProgram> next, SubmissionRetirement& queue, std::uint64_t serial) {
        queue.replace(pipeline_, std::move(next), serial);
    }
    const rhi::GpuImage& image() const{return image_;}
    VkImageView view() const{return view_;}
private:
    RenderContext context_;
    ViewColorTransfer transfer_;
    bool displayMaskEnabled_=false;
    rhi::GpuImage image_{};
    VkImageView view_=VK_NULL_HANDLE;
    VkRenderPass pass_=VK_NULL_HANDLE;
    VkFramebuffer framebuffer_=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_=VK_NULL_HANDLE;
    VkDescriptorPool pool_=VK_NULL_HANDLE;
    VkDescriptorSet set_=VK_NULL_HANDLE;
    VkPipelineLayout layout_=VK_NULL_HANDLE;
    std::unique_ptr<ResolveProgram> pipeline_;
    std::unique_ptr<ColorGradingLutGpu> lut_;
    std::unique_ptr<SpatialAntiAliasing> spatial_;
    void destroy() noexcept;
};
}
