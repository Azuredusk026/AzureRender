#include "support/VulkanComputeFixture.hpp"
#include "render/SceneMultisampling.hpp"
#include "resources/BinaryFile.hpp"
#include <array>
#include <cmath>
using namespace azurerender;
namespace {
float halfFloat(std::uint16_t value){unsigned exponent=(value>>10)&31;float fraction=float(value&1023)/1024;return (value&32768?-1.F:1.F)*(exponent?std::ldexp(1+fraction,int(exponent)-15):std::ldexp(fraction,-14));}
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
}
int main(int argc,char** argv)try{
    if(argc!=2)throw std::invalid_argument("Expected shaders");test::VulkanComputeFixture host(true,true);auto& backend=*host.backend;
    if(!backend.supportsSampleShading()||!host.properties.limits.standardSampleLocations)return 77;
    std::cout<<"Scene multisampling device: "<<host.properties.deviceName<<'\n';unsigned checked=0;
    for(unsigned configuration=0;configuration<3;++configuration){
      const bool stencil=configuration!=0;
      const auto count=configuration==2?VK_SAMPLE_COUNT_2_BIT:VK_SAMPLE_COUNT_4_BIT;
      const auto depthAspect=VK_IMAGE_ASPECT_DEPTH_BIT|(stencil?VK_IMAGE_ASPECT_STENCIL_BIT:0U);
      for(unsigned minimum=0;minimum<3;++minimum){
        std::array<VkFormat,3> formats{VK_FORMAT_R16G16B16A16_SFLOAT,stencil?VK_FORMAT_D32_SFLOAT_S8_UINT:VK_FORMAT_D32_SFLOAT,minimum==2?VK_FORMAT_R32G32B32A32_SFLOAT:minimum?VK_FORMAT_R32_SFLOAT:VK_FORMAT_R8G8B8A8_UNORM};
        bool supported=true;
        for(unsigned i=0;i<3;++i){
            const auto mask=backend.imageSampleCounts(formats[i],VK_IMAGE_USAGE_SAMPLED_BIT|
                (i==1?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
            std::cout<<"format="<<formats[i]<<" supported="<<mask<<" requested="<<count<<'\n';
            if(!(mask&count))supported=false;
        }
        if(!supported&&!stencil)return 77;
        std::array<rhi::GpuImage,6> images{};std::array<rhi::GpuBuffer,3> buffers{};std::vector<SceneMultisampleDestination> destinations(2);
        VkDescriptorSetLayout emptySet{};VkShaderModule vertex{},fragment{};VkPipelineLayout layout{};VkPipeline pipeline{},writer{};std::unique_ptr<SceneMultisampling> target;
        std::array<rhi::GpuImage, 6> snapshotImages{};
        std::vector<SceneMultisampleDestination> snapshots(2);
        std::unique_ptr<SceneMultisampling> snapshot;
        auto cleanup=std::unique_ptr<void,std::function<void(void*)>>(&host,[&](void*){
            if(writer)backend.destroyPipeline(writer);if(pipeline)backend.destroyPipeline(pipeline);if(layout)backend.destroyPipelineLayout(layout);
            if(emptySet)backend.destroyDescriptorSetLayout(emptySet);if(fragment)backend.destroyShaderModule(fragment);if(vertex)backend.destroyShaderModule(vertex);target.reset();
            snapshot.reset();
            for (auto& slot : snapshots) for (auto view : slot.views) if (view) backend.destroyImageView(view);
            for (auto& image : snapshotImages) if (image.image) host.allocator.destroyImage(image);
            for(const auto& destination:destinations)for(auto view:destination.views)if(view)backend.destroyImageView(view);
            for(auto& image:images)if(image.image)host.allocator.destroyImage(image);for(auto& buffer:buffers)if(buffer.buffer)host.allocator.destroyBuffer(buffer);
        });
        for(unsigned d=0;d<2;++d)for(unsigned i=0;i<3;++i){
            images[d*3+i]=host.allocator.createImage2D(32,32,formats[i],VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|(i==1?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
            destinations[d].images[i]=images[d*3+i].image;destinations[d].views[i]=backend.createImageView(images[d*3+i].image,formats[i],i==1?depthAspect:VK_IMAGE_ASPECT_COLOR_BIT,1);
        }
        for(unsigned i=0;i<3;++i)buffers[i]=host.allocator.createBuffer(32*32*(i==0?8:i==2&&minimum==2?16:4),VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        const auto policy = minimum == 2 ? SceneSecondaryResolve::MinimumDepthSample
                           : minimum ? SceneSecondaryResolve::Minimum : SceneSecondaryResolve::Average;
        const auto createPrimary = [&](VkExtent2D extent, SceneMultisampling::SourcePassLease previous) {
            return std::make_unique<SceneMultisampling>(
                backend, host.allocator, extent, formats[1], formats[2], policy, 2, destinations, argv[1],
                false, count, nullptr, std::move(previous));
        };
        // Build geometry pipelines before allocating the final raster. The probe
        // below still submits and reads back all 32 x 32 pixels of both slots.
        constexpr VkExtent2D small{19, 13};
        try{
            target = createPrimary(small, {});
        }catch(const std::runtime_error& error){
            if(supported||std::string(error.what()).find("requested multisample attachment")==std::string::npos)throw;
            std::cout<<"Unavailable samples="<<count<<" reason="<<error.what()<<'\n';
            cleanup.reset();
            require(!host.errors.load()&&!host.allocator.statistics().liveImages&&!host.allocator.statistics().liveBuffers,
                    "Resource leak on unsupported sample count");
            continue;
        }
        require(supported,"An unsupported sample count succeeded");
        const auto depthUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (minimum == 0 && (backend.imageSampleCounts(VK_FORMAT_R32_SFLOAT, depthUsage) & count) &&
            backend.supportsSampledImage(VK_FORMAT_R32_SFLOAT, false)) {
            for (unsigned slot = 0; slot < 2; ++slot) {
                for (unsigned i = 0; i < 3; ++i) {
                    auto& texture = snapshotImages[slot * 3 + i];
                    const VkFormat format = i == 2 ? VK_FORMAT_R32_SFLOAT : formats[i];
                    const auto usage = i == 1 ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT :
                                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
                    texture = host.allocator.createImage2D(
                        32, 32, format, usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
                    snapshots[slot].images[i] = texture.image;
                    snapshots[slot].views[i] = backend.createImageView(
                        texture.image, format, i == 1 ? depthAspect : VK_IMAGE_ASPECT_COLOR_BIT, 1);
                }
            }
            snapshot = std::make_unique<SceneMultisampling>(
                backend, host.allocator, small, formats[1], VK_FORMAT_R32_SFLOAT,
                SceneSecondaryResolve::Minimum, 2, snapshots, argv[1], true, count,
                target->snapshotAttachments().lock());
            require(snapshot->reusesPrimaryAttachments() && snapshot->reusedByteSize() > 0,
                    "No shared color and depth storage");
        }
        const auto stride = ((minimum == 2 ? 28ULL : 16ULL) + (stencil ? 4ULL : 0ULL)) * count * 2;
        require(target->byteSize() == small.width * small.height * stride, "Incorrect initial source budget");
        require(target->sourceView(0,2)!=VK_NULL_HANDLE&&target->sourceView(1,2)!=target->sourceView(0,2),"Source views belong to distinct in-flight slots");
        try{target->sourceView(2,0);throw std::runtime_error("Invalid source slot accepted");}catch(const std::out_of_range&){}
        try{target->sourceView(0,3);throw std::runtime_error("Invalid source attachment accepted");}catch(const std::out_of_range&){}
        std::cout<<"Source estimated bytes="<<target->byteSize()<<", allocated bytes="<<target->allocatedByteSize()<<" secondaryMinimum="<<minimum<<'\n';
        vertex=backend.createShaderModule(readBinaryFile(std::string(argv[1])+"/probes/multisample_probe.vert.spv"));fragment=backend.createShaderModule(readBinaryFile(std::string(argv[1])+"/probes/scene_multisample_probe.frag.spv"));
        rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT,8};emptySet=backend.createDescriptorSetLayout({});layout=backend.createPipelineLayout(emptySet,&push);
        rhi::GraphicsPipelineDesc p;p.vertexShader=vertex;p.fragmentShader=fragment;p.layout=layout;p.renderPass=target->renderPass();p.colorAttachmentCount=2;
        p.rasterizationSamples=count;p.minSampleShading=1;p.cullMode=VK_CULL_MODE_NONE;p.depthCompare=VK_COMPARE_OP_ALWAYS;
        if(stencil){
            auto write=p;
            write.stencil=VkStencilOpState{VK_STENCIL_OP_KEEP,VK_STENCIL_OP_INCREMENT_AND_CLAMP,VK_STENCIL_OP_KEEP,
                                          VK_COMPARE_OP_EQUAL,255,255,0};
            write.colorWriteMasks={0,0};write.depthWrite=false;
            writer=backend.createGraphicsPipeline(write);
            p.stencil=VkStencilOpState{VK_STENCIL_OP_KEEP,VK_STENCIL_OP_KEEP,VK_STENCIL_OP_KEEP,
                                       VK_COMPARE_OP_EQUAL,255,0,1};
        }
        pipeline=backend.createGraphicsPipeline(p);
        {
            const auto source = target->sourcePassLease();
            const auto previous = target->snapshotAttachments();
            const auto prepass = snapshot ? snapshot->sourcePassLease() : nullptr;
            snapshot.reset();
            target.reset();
            require(previous.expired(), "Retained source pass kept the previous attachments alive");
            target = createPrimary({32,32}, source);
            require(target->renderPass() == p.renderPass && target->sourcePassLease() == source &&
                    target->byteSize() == 32 * 32 * stride, "Resized raster must preserve the original drawing pass");
            if (prepass) {
                snapshot = std::make_unique<SceneMultisampling>(
                    backend, host.allocator, VkExtent2D{32,32}, formats[1], VK_FORMAT_R32_SFLOAT,
                    SceneSecondaryResolve::Minimum, 2, snapshots, argv[1], true, count,
                    target->snapshotAttachments().lock(), prepass);
                require(snapshot->sourcePassLease() == prepass && snapshot->reusesPrimaryAttachments(),
                        "Snapshot must keep its pass while borrowing the replacement images");
            }
        }
        for(unsigned phase=0;phase<2;++phase){
            RenderGraph graph;auto sources=target->importSources(graph,phase,"samples");std::array<RenderGraph::ResourceId,3> outputs{};
            for(unsigned i=0;i<3;++i){rhi::ImageBarrierDesc initial;initial.image=destinations[phase].images[i];if(i==1)initial.aspectMask=depthAspect;outputs[i]=graph.importImage("resolved",initial);}
            if (snapshot) {
                const auto shared = snapshot->importSources(graph, phase, "prepass",
                    std::array<RenderGraph::ResourceId, 2>{sources[0], sources[1]});
                std::array<RenderGraph::ResourceId, 3> saved{};
                for (unsigned i = 0; i < 3; ++i) {
                    rhi::ImageBarrierDesc state;
                    state.image = snapshots[phase].images[i];
                    state.aspectMask = i == 1 ? depthAspect : VK_IMAGE_ASPECT_COLOR_BIT;
                    saved[i] = graph.importImage("snapshot-" + std::to_string(i), state);
                }
                rhi::RenderPassBeginDesc pass;
                pass.renderPass = snapshot->renderPass();
                pass.framebuffer = snapshot->framebuffer(phase);
                pass.extent = {32,32};
                pass.clearValues.resize(3);
                pass.clearValues[0].color.float32[0] = 4.F + phase;
                pass.clearValues[0].color.float32[3] = 2.F;
                pass.clearValues[1].depthStencil = {.625F, 0};
                pass.clearValues[2].color.float32[0] = .75F + phase;
                const auto prepass = graph.addGraphicsPass("prepass", pass, [](rhi::ICommandRecorder&) {});
                for (unsigned i = 0; i < 3; ++i)
                    graph.attachment(prepass, shared[i],
                        i == 1 ? RenderGraphUsage::DepthAttachment : RenderGraphUsage::ColorAttachment,
                        i == 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                snapshot->schedule(graph, phase, phase, shared, saved, "snapshot-resolve");
            }
            rhi::RenderPassBeginDesc begin;begin.renderPass=target->renderPass();begin.framebuffer=target->framebuffer(phase);begin.extent={32,32};begin.clearValues.resize(3);begin.clearValues[1].depthStencil={1,0};
            auto producer=graph.addGraphicsPass("scene",begin,[&](rhi::ICommandRecorder& commands){commands.setViewport(32,32);commands.setScissor({32,32});commands.bindPipeline(pipeline);
                const std::array<unsigned,2> values{phase,minimum};commands.pushConstants(layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,values.data(),8);
                if(writer){commands.bindPipeline(writer);commands.draw(3);commands.bindPipeline(pipeline);}
                commands.draw(3);});
            for(unsigned i=0;i<3;++i)graph.attachment(producer,sources[i],i==1?RenderGraphUsage::DepthAttachment:RenderGraphUsage::ColorAttachment,i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            target->schedule(graph,phase,phase,sources,outputs,"resolve");std::string error;require(graph.compile(error),error.c_str());
            host.submit([&](rhi::ICommandRecorder& commands,VkCommandBuffer){graph.execute(&commands);});
        }
        // Read both destinations after both source slots have rendered.
        for(unsigned phase=0;phase<2;++phase){
            const auto read = [&](const SceneMultisampleDestination& source) {
                host.submit([&](rhi::ICommandRecorder& commands,VkCommandBuffer raw){for(unsigned i=0;i<3;++i){
                    rhi::ImageBarrierDesc barrier;barrier.image=source.images[i];barrier.aspectMask=i==1?depthAspect:VK_IMAGE_ASPECT_COLOR_BIT;
                    barrier.oldLayout=i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                    barrier.srcStageMask=VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;barrier.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;
                    barrier.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;commands.imageBarrier(barrier);
                    VkBufferImageCopy copy{};copy.imageSubresource={static_cast<VkImageAspectFlags>(i==1?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT),0,0,1};copy.imageExtent={32,32,1};
                    vkCmdCopyImageToBuffer(raw,barrier.image,barrier.newLayout,buffers[i].buffer,1,&copy);
                    rhi::BufferBarrierDesc read;read.buffer=buffers[i].buffer;read.size=buffers[i].size;read.srcStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;read.dstStageMask=VK_PIPELINE_STAGE_HOST_BIT;
                    read.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;read.dstAccessMask=VK_ACCESS_HOST_READ_BIT;commands.bufferBarrier(read);
                }});
                for(auto& buffer:buffers)host.allocator.invalidate(buffer,0,buffer.size);
            };
            read(destinations[phase]);
            auto hdr=static_cast<const std::uint16_t*>(buffers[0].mapped);auto depth=static_cast<const float*>(buffers[1].mapped);
            auto normal=static_cast<const std::uint8_t*>(buffers[2].mapped);auto linear=static_cast<const float*>(buffers[2].mapped);
            const std::array<float,4> expected{.5F+2*phase,.5F,count==VK_SAMPLE_COUNT_2_BIT?.125F:.375F,1};
            for(unsigned pixel=0;pixel<1024;++pixel){for(unsigned c=0;c<4;++c){require(std::abs(halfFloat(hdr[pixel*4+c])-expected[c])<.002F,"HDR sample mean or source-slot isolation differs");++checked;}
                require(std::abs(depth[pixel]-(.2F+.3F*phase))<1e-6F,"Depth resolve must select nearest covered sample");++checked;
                if(minimum==2){const std::array<float,4> metadata{.3F,4,7,.9F};
                    for(unsigned c=0;c<4;++c){require(std::abs(linear[pixel*4+c]-metadata[c])<1e-6F,"Resolved metadata must come from one minimum-depth sample");++checked;}}
                else if(minimum){require(std::abs(linear[pixel]-.3F)<1e-6F,"Linear secondary depth must resolve minimum");++checked;}
                else for(unsigned c=0;c<4;++c){require(std::abs(int(normal[pixel*4+c])-128)<=1,"Normal attachment must resolve arithmetic mean");++checked;}
            }
            if (snapshot) {
                read(snapshots[phase]);
                const float packed = count == VK_SAMPLE_COUNT_2_BIT ? 10.F : 170.F;
                for (unsigned p = 0; p < 1024; ++p) {
                    require(halfFloat(hdr[p * 4]) == 4.F + phase && halfFloat(hdr[p * 4 + 3]) == packed &&
                            depth[p] == .625F && linear[p] == .75F + phase,
                            "A primary clear affected resolved snapshot color, depth or receiver masks");
                }
                std::cout << "Shared sample images: count=" << count << " slot=" << phase
                          << " stencil=" << stencil << " reused=" << snapshot->reusedByteSize() << '\n';
            }
        }
        cleanup.reset();require(!host.errors.load()&&!host.allocator.statistics().liveImages&&!host.allocator.statistics().liveBuffers,"Scene target validation or resource retirement failed");
    }
    }
    std::cout<<"Scene multisampling GPU: "<<checked<<" HDR, normal and nearest-depth values; two in-flight source slots, preserved destinations and resource retirement passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
