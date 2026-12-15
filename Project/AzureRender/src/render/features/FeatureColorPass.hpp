#pragma once

#include "extensions/ISceneRenderer.hpp"
#include "render/features/FeatureGpuResources.hpp"

namespace azurerender {
// A color load pass for layers that preserve scene geometry. Framebuffers borrow
// the view attachments for one swapchain generation.
class FeatureColorPass final {
public:
    FeatureColorPass(const RenderContext& context, const std::string& vertex, const std::string& fragment,
                     VkPipelineLayout layout, bool depth, rhi::PrimaryColorBlend blend = rhi::PrimaryColorBlend::Alpha)
        : backend_(*context.rhi), layout_(layout), depth_(depth) {
        rhi::RenderPassDesc render;
        render.attachments.push_back({context.sceneColorFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,false,true,false,true});
        if (depth) {
            render.depthAttachment = 1;
            render.attachments.push_back({context.depthFormat, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,false,true,true,true});
        }
        VkShaderModule vs{},fs{};
        try {
            pass_ = backend_.createRenderPass(render);
            vs = backend_.createShaderModule(readBinaryFile(context.shaderDirectory+"/"+vertex+".spv"));
            fs = backend_.createShaderModule(readBinaryFile(context.shaderDirectory+"/"+fragment+".spv"));
            rhi::GraphicsPipelineDesc desc;
            desc.vertexShader=vs;desc.fragmentShader=fs;desc.layout=layout;desc.renderPass=pass_;
            desc.colorAttachmentCount=1;desc.cullMode=VK_CULL_MODE_NONE;
            desc.depthTest=desc.depthWrite=depth;
            desc.primaryColorBlend=blend;desc.alphaBlend=!depth;desc.premultipliedAlpha=!depth;
            pipeline_=backend_.createGraphicsPipeline(desc);
        } catch (...) {
            if (vs) backend_.destroyShaderModule(vs);
            if (fs) backend_.destroyShaderModule(fs);
            release();throw;
        }
        backend_.destroyShaderModule(vs);backend_.destroyShaderModule(fs);
    }
    FeatureColorPass(const FeatureColorPass&) = delete;
    ~FeatureColorPass() { release(); }
    template<class Push>
    RenderGraph::PassId schedule(RenderGraph& graph, const SceneGraphResources& resources, VkExtent2D extent,
                                 const char* name, VkDescriptorSet set, const Push& push, unsigned vertices = 3) {
        return scheduleDraw(graph, resources, extent, name, set, push,
                            [vertices](auto& commands) { commands.draw(vertices); });
    }
    template<class Push>
    RenderGraph::PassId scheduleIndexed(RenderGraph& graph, const SceneGraphResources& resources, VkExtent2D extent,
                                        const char* name, VkDescriptorSet set, const Push& push,
                                        RenderGraph::ResourceId indices, std::uint32_t count) {
        const auto buffer = graph.buffer(indices);
        if (!buffer || !count) throw std::invalid_argument("Missing feature index data");
        const auto pass = scheduleDraw(graph, resources, extent, name, set, push, [buffer, count](auto& commands) {
            commands.bindIndexBuffer(buffer, 0);
            commands.drawIndexed(count, 0);
        });
        graph.use(pass, indices, RenderGraphUsage::IndexBuffer, false);
        return pass;
    }

private:
    template<class Push, class Draw>
    RenderGraph::PassId scheduleDraw(RenderGraph& graph, const SceneGraphResources& resources, VkExtent2D extent,
                                    const char* name, VkDescriptorSet set, const Push& push, Draw draw) {
        const auto color = graph.imageView(resources.color);
        const auto depth = depth_ ? graph.imageView(resources.depth) : VK_NULL_HANDLE;
        if (!color || (depth_ && !depth)) throw std::logic_error("Missing feature render target view");
        const auto key=std::make_pair(color,depth);
        auto found=frames_.find(key);
        if(found==frames_.end()){
            rhi::FramebufferDesc desc{pass_,{color},extent.width,extent.height};
            if(depth_) desc.attachments.push_back(depth);
            found=frames_.emplace(key,backend_.createFramebuffer(desc)).first;
        }
        const auto pass=graph.addGraphicsPass(name, {pass_,found->second,extent,{}}, [=](auto& commands) {
            commands.setViewport(float(extent.width),float(extent.height));commands.setScissor(extent);
            commands.bindPipeline(pipeline_);commands.bindDescriptorSet(layout_,set);
            commands.pushConstants(layout_,depth_ ? VkShaderStageFlags(VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                                                   : VkShaderStageFlags(VK_SHADER_STAGE_FRAGMENT_BIT),0,&push,sizeof(push));
            draw(commands);
        });
        graph.attachment(pass,resources.color,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true);
        if(depth_) graph.attachment(pass,resources.depth,RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true);
        return pass;
    }
    void release() noexcept {
        for(auto [key,frame]:frames_)backend_.destroyFramebuffer(frame);
        if(pipeline_)backend_.destroyPipeline(pipeline_);
        if(pass_)backend_.destroyRenderPass(pass_);
    }
    rhi::IRhi& backend_;
    VkPipelineLayout layout_{};
    bool depth_;
    VkRenderPass pass_{};
    VkPipeline pipeline_{};
    std::map<std::pair<VkImageView,VkImageView>,VkFramebuffer> frames_;
};
} // namespace azurerender
