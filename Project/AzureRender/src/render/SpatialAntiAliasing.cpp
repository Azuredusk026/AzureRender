#include "SpatialAntiAliasing.hpp"
#include "RenderGraph.hpp"
#include "resources/BinaryFile.hpp"
#include <array>
#include <filesystem>

namespace azurerender {
namespace {
VkPipeline makePipeline(rhi::IRhi& backend,const std::string& shaders,const char* shader,
                        VkRenderPass pass,VkPipelineLayout layout) {
    VkPipeline pipeline=VK_NULL_HANDLE;
    VkShaderModule vertex=VK_NULL_HANDLE,fragment=VK_NULL_HANDLE;
    try {
        vertex=backend.createShaderModule(readBinaryFile((std::filesystem::u8path(shaders)/"fullscreen_triangle.vert.spv").u8string()));
        fragment=backend.createShaderModule(readBinaryFile((std::filesystem::u8path(shaders)/shader).u8string()));
        rhi::GraphicsPipelineDesc desc;
        desc.vertexShader=vertex;
        desc.fragmentShader=fragment;
        desc.cullMode=VK_CULL_MODE_NONE;
        desc.depthTest=desc.depthWrite=false;
        desc.colorAttachmentCount=1;
        desc.renderPass=pass;
        desc.layout=layout;
        pipeline=backend.createGraphicsPipeline(desc);
    } catch (...) {
        if (vertex) backend.destroyShaderModule(vertex);
        if (fragment) backend.destroyShaderModule(fragment);
        throw;
    }
    backend.destroyShaderModule(vertex);
    backend.destroyShaderModule(fragment);
    return pipeline;
}
}

SpatialAntiAliasing::SpatialAntiAliasing(rhi::IRhi& backend,VkExtent2D extent,
    const std::string& shaders,VkRenderPass outputPass,VkExtent2D output,bool ssaa)
    : SpatialAntiAliasing(backend,extent,shaders,outputPass,Program::Native,ssaa) {
    if (!output.width && !output.height) return;
    if (!output.width || !output.height || (ssaa && ((extent.width | extent.height) & 1U)))
        throw std::invalid_argument("Invalid display or supersampling extent");
    const VkExtent2D input = ssaa ? VkExtent2D{extent.width/2,extent.height/2} : extent;
    if (input.width>output.width || input.height>output.height ||
        (input.width==output.width && input.height==output.height)) return;

    // All stages have an identical sampler binding and a 16-byte push range.
    // Each swapchain image owns its own intermediates through submission retirement.
    sharpen_.reset(new SpatialAntiAliasing(backend,output,shaders,outputPass,Program::Rcas,false));
    filtered_.reset(new SpatialAntiAliasing(backend,input,shaders,sharpen_->inputPass(),Program::Easu,false));
    prefilter_=makePipeline(backend,shaders,"spatial_antialiasing.frag.spv",filtered_->inputPass(),layout_);
}
SpatialAntiAliasing::SpatialAntiAliasing(rhi::IRhi& backend,VkExtent2D extent,
    const std::string& shaders,VkRenderPass outputPass,Program program,bool ssaa)
    :supersampled_(ssaa),backend_(backend){
    const char* shader = program==Program::Rcas ? "fsr1_rcas.frag.spv" :
        program==Program::Easu ? "fsr1_easu.frag.spv" : "spatial_antialiasing.frag.spv";
    if(!extent.width||!extent.height||!outputPass)throw std::invalid_argument("Spatial AA requires a nonempty extent and output pass");
    if(!backend_.supportsSampledImage(kLinearFormat,true))throw std::runtime_error("Spatial AA requires linear RGBA16F sampling");
    try{
        image_=backend_.allocator().createImage2D(extent.width,extent.height,kLinearFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
        view_=backend_.createImageView(image_.image,kLinearFormat,VK_IMAGE_ASPECT_COLOR_BIT,1);
        rhi::RenderPassDesc pass;pass.attachments={{kLinearFormat,VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,false,true,false}};pass.externalReadDependency=true;
        pass_=backend_.createRenderPass(pass);
        framebuffer_=backend_.createFramebuffer({pass_,{view_},extent.width,extent.height});
        rhi::SamplerDesc sampler;sampler.filter=VK_FILTER_LINEAR;
        sampler.addressU=sampler.addressV=sampler.addressW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.maxLod=0;sampler.mipmapLinear=false;sampler_=backend_.createSampler(sampler);
        setLayout_=backend_.createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}});
        pool_=backend_.createDescriptorPool({{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1}},1});
        set_=backend_.allocateDescriptorSets(pool_,setLayout_,1).at(0);
        backend_.writeDescriptorImage({set_,0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,view_,sampler_,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT,16};layout_=backend_.createPipelineLayout(setLayout_,&push);
        pipeline_=makePipeline(backend,shaders,shader,outputPass,layout_);
    }catch(...){release();throw;}
}
SpatialAntiAliasing::~SpatialAntiAliasing(){release();}
void SpatialAntiAliasing::release() noexcept{
    if(prefilter_)backend_.destroyPipeline(prefilter_);
    if(pipeline_)backend_.destroyPipeline(pipeline_);
    if(layout_)backend_.destroyPipelineLayout(layout_);
    if(pool_)backend_.destroyDescriptorPool(pool_);
    if(setLayout_)backend_.destroyDescriptorSetLayout(setLayout_);
    if(framebuffer_)backend_.destroyFramebuffer(framebuffer_);
    if(pass_)backend_.destroyRenderPass(pass_);
    if(sampler_)backend_.destroySampler(sampler_);
    if(view_)backend_.destroyImageView(view_);
    backend_.allocator().destroyImage(image_);
}
std::uint32_t SpatialAntiAliasing::prepareDisplay(RenderGraph& graph,std::uint32_t input,int mode,bool diagnostic,SceneUpscalingFrame* trace) const {
    if (!upscaling() || diagnostic) return input;
    if (mode<0 || mode>2 || (mode==2)!=supersampled_)
        throw std::invalid_argument("Inconsistent spatial filter mode");

    const auto append = [&](const char* name,const SpatialAntiAliasing& target,VkPipeline pipeline,
                            VkPipelineLayout layout,VkDescriptorSet set,std::array<float,4> options) {
        rhi::ImageBarrierDesc image{};
        image.image=target.image_.image;
        image.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        const auto result=graph.importImage(name,image,target.view_);
        const VkExtent2D size{target.image_.width,target.image_.height};
        const rhi::RenderPassBeginDesc begin{target.pass_,target.framebuffer_,size,{}};
        const bool easu=&target==sharpen_.get();
        const VkExtent2D sampled{filtered_->image_.width,filtered_->image_.height};
        const auto pass=graph.addCommandPass(name,[begin,size,pipeline,layout,set,options,trace,easu,sampled](rhi::ICommandRecorder& commands) {
            commands.beginRenderPass(begin);
            commands.setViewport(float(size.width),float(size.height));
            commands.setScissor(size);
            commands.bindPipeline(pipeline);
            commands.bindDescriptorSet(layout,set);
            commands.pushConstants(layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,options.data(),sizeof(options));
            commands.draw(3);
            commands.endRenderPass();
            if (trace && easu) {
                trace->input=sampled;
                trace->output=size;
                trace->easu=true;
            }
        });
        graph.use(pass,input,RenderGraphUsage::Sampled,false);
        graph.attachment(pass,result,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        input=result;
    };
    if (mode!=0)
        append("spatial-prefilter",*filtered_,prefilter_,layout_,set_,{float(mode),0,0,0});
    append("fsr1-easu",*sharpen_,filtered_->pipeline_,filtered_->layout_,mode==0 ? set_ : filtered_->set_,
        {float(sharpen_->image_.width),float(sharpen_->image_.height),0,0});
    return input;
}

void SpatialAntiAliasing::resolve(rhi::ICommandRecorder& commands,int mode,bool encodeSrgb,bool bypassEdge,SceneUpscalingFrame* trace) const{
    if(mode<0||mode>2)throw std::invalid_argument("Spatial AA mode must be within 0..2");
    if (upscaling() && !bypassEdge) {
        constexpr float sharpnessStops=0.2F;
        const std::array<float,4> options{sharpnessStops,encodeSrgb?1.F:0.F,0,0};
        commands.bindPipeline(sharpen_->pipeline_);
        commands.bindDescriptorSet(sharpen_->layout_,sharpen_->set_);
        commands.pushConstants(sharpen_->layout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,options.data(),sizeof(options));
        commands.draw(3);
        if (trace) {
            trace->display=true;
            trace->rcas=true;
            trace->sharpnessStops=options[0];
        }
        return;
    }
    const std::array<float,4> parameters{float(mode),encodeSrgb?1.F:0.F,bypassEdge?1.F:0.F,0};
    commands.bindPipeline(pipeline_);commands.bindDescriptorSet(layout_,set_);
    commands.pushConstants(layout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,parameters.data(),sizeof(parameters));commands.draw(3);
    if (trace) trace->display=true;
}
}
