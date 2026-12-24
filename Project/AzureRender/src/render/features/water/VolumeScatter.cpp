#include "render/features/water/VolumeScatter.hpp"
#include "render/RenderContext.hpp"

namespace azurerender::water {

void VolumeScatter::initialize(const RenderContext& context) {
    if (kernel_) return;
    auto& gpu=*context.rhi;
    constexpr auto cs=VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr auto storage=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr auto sampled=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    const std::vector<rhi::DescriptorBindingDesc> layout{
        {0,storage,1,cs},{1,sampled,1,cs},{2,storage,1,cs},{3,sampled,1,cs},
        {4,sampled,1,cs},{5,sampled,1,cs},{6,sampled,1,cs},{7,sampled,1,cs},
        {8,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,cs}};
    point_=std::make_unique<FeatureSampler>(gpu,VK_FILTER_NEAREST);
    linear_=std::make_unique<FeatureSampler>(gpu,VK_FILTER_LINEAR);
    const unsigned count=context.maxFramesInFlight;
    bindings_=std::make_unique<FeatureBindings>(gpu,layout,count,rhi::PushConstantRangeDesc{});
    kernel_=std::make_unique<FeatureComputeKernel>(gpu,context.shaderDirectory+"/water_scatter.comp.spv",
                                                  bindings_->layout(),1);
}

std::optional<FeatureImageBinding> VolumeScatter::schedule(
    RenderGraph& graph,const RenderContext& context,const Lighting& lights,
    const FeatureImageBinding* flux,const WaterMediumComponent& settings,const FeatureBuffer& parameters,
    RenderGraph::ResourceId buffer,const FeatureImageBinding& endpoints,const FeatureBuffer& noise,
    RenderGraph::ResourceId ranks) {
    if (!lights.scatter) return {};
    const unsigned scale=settings.fullResolution ? 1 : 2;
    initialize(context);
    const auto slot=context.currentFrame;
    const auto extent=context.renderExtent;
    VkExtent3D size{(extent.width+scale-1)/scale,(extent.height+scale-1)/scale,1};
    auto& result=settings.fullResolution ? full_ : half_;
    if (!result || !result->matches(size)) {
        FeatureTextureBatch batch(*context.rhi);
        batch.add(result,VK_IMAGE_VIEW_TYPE_2D,size,VK_FORMAT_R16G16B16A16_SFLOAT,1,1,
                  {textureUse::computeWrite,textureUse::fragmentRead | textureUse::computeRead});
        batch.commit();
    }
    const auto output=result->import(graph,"water.inscatter");
    bindings_->buffer(slot,2,noise.value());
    bindings_->buffer(slot,0,parameters.value());
    bindings_->sampled(slot,1,endpoints,*point_);
    lights.bind(*bindings_,slot,endpoints,flux,*point_,*linear_);
    bindings_->storage(slot,8,output);
    const auto pass=graph.addCommandPass("water.single-scatter",[this,size,slot](auto& cmd) {
        kernel_->dispatchNoPush(cmd,0,bindings_->set(slot),(size.width+7)/8,(size.height+7)/8);
    });
    for (auto id:{buffer,ranks}) graph.use(pass,id,RenderGraphUsage::Storage,false);
    graph.use(pass,endpoints.resource,RenderGraphUsage::ComputeSampled,false);
    lights.use(graph,pass,flux,RenderGraphUsage::ComputeSampled);
    graph.use(pass,output.resource,RenderGraphUsage::Storage,true);
    return output;
}
void VolumeScatter::resize() noexcept {
    if (bindings_) bindings_->invalidateTargets();
}
} // namespace azurerender::water
