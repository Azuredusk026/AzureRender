#include "render/features/water/WaterDetail.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/RenderContext.hpp"

namespace azurerender::water {
namespace {
constexpr auto cs = VK_SHADER_STAGE_COMPUTE_BIT;
constexpr auto buffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
constexpr auto sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
constexpr unsigned side = 384;
static_assert(side % 8 == 0 && 4ull*side*side*4096 < (1ull<<32));
} // namespace

void CausticMap::initialize(const RenderContext& context) {
    if (kernel_) return;
    auto& gpu = *context.rhi;
    FeatureTextureBatch batch(gpu);
    batch.add(map_, VK_IMAGE_VIEW_TYPE_2D, {side,side,1}, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1,
              {textureUse::computeWrite,textureUse::fragmentRead | textureUse::computeRead});
    batch.commit();
    repeat_ = std::make_unique<FeatureSampler>(gpu,VK_FILTER_LINEAR,true,true);
    deposits_ = std::make_unique<FeatureBuffer>(*context.allocator,side*side*2*sizeof(std::uint32_t),false);
    const std::vector<rhi::DescriptorBindingDesc> layout{
        {0,buffer,1,cs},{1,sampled,1,cs},{2,sampled,1,cs},{3,buffer,1,cs},{4,storage,1,cs}};
    sets_ = std::make_unique<FeatureBindings>(gpu,layout,context.maxFramesInFlight,rhi::PushConstantRangeDesc{});
    kernel_ = std::make_unique<FeatureComputeKernel>(gpu,context.shaderDirectory+"/water_flux.comp.spv",
                                                   sets_->layout(),3);
}

FeatureImageBinding CausticMap::schedule(RenderGraph& graph, const RenderContext& context, const OceanWaves& waves,
                                         const FeatureBuffer& parameters, RenderGraph::ResourceId input) {
    initialize(context);
    const auto slot = context.currentFrame;
    const auto output = map_->import(graph,"water.flux");
    const auto deposits = deposits_->import(graph,"water.deposits");
    sets_->buffer(slot,0,parameters.value());
    sets_->sampled(slot,1,waves.displacement,*repeat_);
    sets_->sampled(slot,2,waves.normalsFoam,*repeat_);
    sets_->buffer(slot,3,deposits_->value());
    sets_->storage(slot,4,output);
    // All three dispatches own a single graph write. The middle one needs
    // read-modify-write access to both counters in every destination cell.
    const auto pass = graph.addCommandPass("water.caustics",[this,slot](auto& cmd) {
        const auto& bins = deposits_->value();
        constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto readWrite = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        constexpr unsigned groups = side/8;
        const auto set = sets_->set(slot);
        kernel_->dispatchNoPush(cmd,0,set,groups,groups);
        cmd.bufferBarrier({bins.buffer,0,bins.size,compute,compute,VK_ACCESS_SHADER_WRITE_BIT,readWrite});
        kernel_->dispatchNoPush(cmd,1,set,groups*2,groups*2);
        cmd.bufferBarrier({bins.buffer,0,bins.size,compute,compute,readWrite,VK_ACCESS_SHADER_READ_BIT});
        kernel_->dispatchNoPush(cmd,2,set,groups,groups);
    });
    graph.use(pass,input,RenderGraphUsage::Storage,false);
    graph.use(pass,waves.displacement.resource,RenderGraphUsage::ComputeSampled,false);
    graph.use(pass,waves.normalsFoam.resource,RenderGraphUsage::ComputeSampled,false);
    graph.use(pass,deposits,RenderGraphUsage::Storage,true);
    graph.use(pass,output.resource,RenderGraphUsage::Storage,true);
    return output;
}

FeatureImageBinding WideGlow::schedule(RenderGraph& graph, const RenderContext& context, const FeatureBuffer& frame,
                                      RenderGraph::ResourceId input, const FeatureImageBinding& endpoints,
                                      const FeatureImageBinding* scattering, unsigned scale) {
    auto& gpu = *context.rhi;
    if (!kernel_) {
        point_ = std::make_unique<FeatureSampler>(gpu,VK_FILTER_NEAREST);
        const std::vector<rhi::DescriptorBindingDesc> layout{
            {0,buffer,1,cs},{1,sampled,1,cs},{2,sampled,1,cs},{3,storage,1,cs}};
        sets_ = std::make_unique<FeatureBindings>(gpu,layout,context.maxFramesInFlight,
                                                 rhi::PushConstantRangeDesc{cs,sizeof(unsigned)});
        kernel_ = std::make_unique<FeatureComputeKernel>(gpu,context.shaderDirectory+"/water_glow.comp.spv",
                                                       sets_->layout(),1);
    }
    const VkExtent3D size{(endpoints.extent.width+7)/8,(endpoints.extent.height+7)/8,1};
    if (!glow_ || !glow_->matches(size)) {
        FeatureTextureBatch batch(gpu);
        batch.add(glow_,VK_IMAGE_VIEW_TYPE_2D,size,VK_FORMAT_R16G16B16A16_SFLOAT,1,1,
                  {textureUse::computeWrite,textureUse::fragmentRead});
        batch.commit();
    }
    const auto output = glow_->import(graph,"water.glow");
    const auto slot = context.currentFrame;
    sets_->buffer(slot,0,frame.value());
    sets_->sampled(slot,1,endpoints,*point_);
    sets_->sampled(slot,2,scattering ? *scattering : endpoints,*point_);
    sets_->storage(slot,3,output);
    const auto pass = graph.addCommandPass("water.wide-glow",[this,size,scale,slot](auto& cmd) {
        kernel_->dispatch(cmd,0,sets_->set(slot),scale,(size.width+7)/8,(size.height+7)/8);
    });
    graph.use(pass,input,RenderGraphUsage::Storage,false);
    graph.use(pass,endpoints.resource,RenderGraphUsage::ComputeSampled,false);
    if (scattering) graph.use(pass,scattering->resource,RenderGraphUsage::ComputeSampled,false);
    graph.use(pass,output.resource,RenderGraphUsage::Storage,true);
    return output;
}
} // namespace azurerender::water
