#pragma once
#include "rhi/Rhi.hpp"
#include <string>
#include <memory>

namespace azurerender {
class RenderGraph;
// Per primary view. The caller keeps this observation alive through graph execution.
// The history only accepts a frame after the queue submission has succeeded.
struct SceneUpscalingFrame {
    VkExtent2D render{},input{},output{};
    std::uint32_t scalePercent=0;
    int mode=0;
    bool enabled=false,diagnostic=false,replay=false,display=false,easu=false,rcas=false;
    float sharpnessStops=0;
    bool edgeFilter = false;
    bool ssaaLineFilter = false;
};
struct SceneUpscalingHistory {
    SceneUpscalingFrame pending{},last{};
    std::uint64_t frames=0,submission=0,easuFrames=0,rcasFrames=0;
    std::uint64_t edgeFilterFrames = 0;
    std::uint64_t ssaaLineFilterFrames = 0;
    SceneUpscalingFrame* begin(VkExtent2D scene,VkExtent2D output,std::uint32_t percent,
                               int mode,bool enabled,bool diagnostic) noexcept {
        pending={scene,scene,output,percent,mode,enabled,diagnostic};
        return &pending;
    }
    void submitted(std::uint64_t serial) noexcept {
        last=pending;
        submission=serial;
        ++frames;
        if (last.easu) ++easuFrames;
        if (last.rcas) ++rcasFrames;
        if (last.edgeFilter) ++edgeFilterFrames;
        if (last.ssaaLineFilter) ++ssaaLineFilterFrames;
    }
};

inline int spatialAntiAliasingMode(int requested, bool temporalReady, bool multisampleReady = false,
                                   bool edgeAfterResolve = false) {
    if(requested<0||requested>4)throw std::invalid_argument("AA mode must be within 0..4");
    if (requested == 4) return !multisampleReady || edgeAfterResolve ? 1 : 0;
    return requested==3?(temporalReady?0:1):requested;
}
// Owns a linear display-color target and a resolve pipeline. The caller owns
// submission retirement, the final framebuffer and its active render pass.
class SpatialAntiAliasing final {
public:
    static constexpr VkFormat kLinearFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
    SpatialAntiAliasing(rhi::IRhi&,VkExtent2D,const std::string& shaderDirectory,VkRenderPass outputPass,
        VkExtent2D outputExtent={},bool supersampled=false,bool ssaaLineFilter=false);
    ~SpatialAntiAliasing();
    SpatialAntiAliasing(const SpatialAntiAliasing&)=delete;
    SpatialAntiAliasing& operator=(const SpatialAntiAliasing&)=delete;
    VkRenderPass inputPass() const{return pass_;}
    VkFramebuffer inputFramebuffer() const{return framebuffer_;}
    const rhi::GpuImage& inputImage() const{return image_;}
    void resolve(rhi::ICommandRecorder&,int mode,bool encodeSrgb,bool bypassEdge=false,
                 SceneUpscalingFrame* trace=nullptr) const;
    bool supersampled() const noexcept { return supersampled_; }
    bool upscaling() const noexcept { return sharpen_ != nullptr; }
    // Append the optional prefilter and EASU passes before resolve draws RCAS.
    std::uint32_t prepareDisplay(RenderGraph&,std::uint32_t linearInput,int mode,bool diagnostic,
                                 SceneUpscalingFrame* trace=nullptr) const;
private:
    enum class Program { Native, Easu, Rcas };
    SpatialAntiAliasing(rhi::IRhi&,VkExtent2D,const std::string&,VkRenderPass,Program,bool);
    bool supersampled_=false;
    bool ssaaLineFilter_=false;
    std::unique_ptr<SpatialAntiAliasing> sharpen_, filtered_;
    VkPipeline prefilter_=VK_NULL_HANDLE;
    rhi::IRhi& backend_;
    rhi::GpuImage image_{};
    VkImageView view_=VK_NULL_HANDLE;
    VkSampler sampler_=VK_NULL_HANDLE;
    VkRenderPass pass_=VK_NULL_HANDLE;
    VkFramebuffer framebuffer_=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_=VK_NULL_HANDLE;
    VkDescriptorPool pool_=VK_NULL_HANDLE;
    VkDescriptorSet set_=VK_NULL_HANDLE;
    VkPipelineLayout layout_=VK_NULL_HANDLE;
    VkPipeline pipeline_=VK_NULL_HANDLE;
    void release() noexcept;
};
}
