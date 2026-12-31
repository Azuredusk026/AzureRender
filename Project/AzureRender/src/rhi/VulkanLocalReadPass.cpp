#include "rhi/VulkanLocalReadPass.hpp"

#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanResult.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace azurerender::rhi {
namespace {
constexpr auto hdrLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr auto zLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
constexpr auto readable = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto readableZ = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
constexpr auto local = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
constexpr auto fragment = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
constexpr auto colorOut = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr auto depthTests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
constexpr auto colorWrite = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
constexpr auto depthWrite = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
constexpr unsigned unused = VK_ATTACHMENT_UNUSED;

struct Mapping {
    std::array<unsigned,4> locations{0,1,2,3}, indices{0,1,unused,unused};
    VkRenderingInputAttachmentIndexInfoKHR inputs{VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO_KHR};
    VkRenderingAttachmentLocationInfoKHR outputs{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO_KHR};
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    Mapping(const std::array<VkFormat,4>& formats, VkFormat depth, bool stencil) {
        inputs.colorAttachmentCount=4;
        inputs.pColorAttachmentInputIndices=indices.data();
        inputs.pDepthInputAttachmentIndex=&unused;
        inputs.pStencilInputAttachmentIndex=&unused;
        outputs.colorAttachmentCount=4;
        outputs.pColorAttachmentLocations=locations.data();
        rendering.colorAttachmentCount=4;
        rendering.pColorAttachmentFormats=formats.data();
        rendering.depthAttachmentFormat=depth;
        rendering.stencilAttachmentFormat=stencil?depth:VK_FORMAT_UNDEFINED;
    }
    void attach(VkGraphicsPipelineCreateInfo& pipeline) {
        rendering.pNext=&outputs;
        outputs.pNext=&inputs;
        pipeline.pNext=&rendering;
        pipeline.renderPass=VK_NULL_HANDLE;
        pipeline.subpass=0;
    }
};

VkImageMemoryBarrier changeLayout(VkImage image, VkImageAspectFlags aspects, VkImageLayout oldLayout,
                                  VkImageLayout newLayout, VkAccessFlags source, VkAccessFlags destination) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image=image;
    barrier.subresourceRange={aspects,0,1,0,1};
    barrier.oldLayout=oldLayout;
    barrier.newLayout=newLayout;
    barrier.srcAccessMask=source;
    barrier.dstAccessMask=destination;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    return barrier;
}

using Variants = std::unordered_map<VkPipeline,VkPipeline>;
struct Shaders {
    VulkanRhi& rhi;
    VkShaderModule vertex{}, fragment{};
    ~Shaders() {
        if(fragment) rhi.destroyShaderModule(fragment);
        if(vertex) rhi.destroyShaderModule(vertex);
    }
};
}  // namespace

struct VulkanLocalReadPass::Impl {
    VulkanRhi& rhi;
    VkDevice device;
    VkPipelineCache cache;
    const std::array<VkFormat,4> formats;
    VkFormat depthFormat;
    bool stencil, dynamic;
    VkRenderPass geometry{}, shade{}, combined{};
    std::array<VkPipeline,3> consumers{};
    std::array<VkDescriptorSetLayout,2> sets{};
    std::array<VkPipelineLayout,2> layouts{};
    VkSampler sampler{};
    VkQueryPool queries{};
    std::uint64_t tickMask=0;
    double tickMs=0;
    std::vector<LocalReadSample> pending;
    std::mutex variantMutex;
    Variants subpassVariants, dynamicVariants;
    PFN_vkCmdSetRenderingAttachmentLocationsKHR setLocations{};
    PFN_vkCmdSetRenderingInputAttachmentIndicesKHR setIndices{};

    // One set of immutable descriptors and framebuffer objects per output image.
    // The host guarantees that an acquired image has retired before its next use.
    struct Frame {
        VkDevice device;
        VulkanRhi& rhi;
        VkExtent2D extent{};
        std::array<VkImageView,3> hostViews{};
        VkImageView depth{};
        GpuImage radiance{};
        VkImageView view{};
        VkFramebuffer first{}, second{}, pair{};
        VkDescriptorPool pool{};
        std::array<VkDescriptorSet,3> input{};
        Frame(VulkanRhi& backend,VkDevice gpu):device(gpu),rhi(backend){}
        ~Frame() {
            for(auto fb:{first,second,pair}) if(fb) vkDestroyFramebuffer(device,fb,nullptr);
            if(pool) vkDestroyDescriptorPool(device,pool,nullptr);
            if(view) rhi.destroyImageView(view);
            if(radiance.image) rhi.allocator_->destroyImage(radiance);
        }
    };
    std::unordered_map<VkImageView,std::unique_ptr<Frame>> frames;

    Impl(VulkanRhi& backend,const Setup& s)
        : rhi(backend),device(backend.device_),cache(backend.pipelineCache_),
          formats{s.color,s.normal,VK_FORMAT_R8_UNORM,s.color},depthFormat(s.depth),
          stencil(s.stencil),dynamic(s.dynamic),pending(s.frameSlots) {}
    ~Impl() {
        frames.clear();
        if(queries) vkDestroyQueryPool(device,queries,nullptr);
        for(auto table:{&subpassVariants,&dynamicVariants})
            for(auto& pipeline:*table) vkDestroyPipeline(device,pipeline.second,nullptr);
        for(auto p:consumers) if(p) vkDestroyPipeline(device,p,nullptr);
        for(auto layout:layouts) if(layout) vkDestroyPipelineLayout(device,layout,nullptr);
        for(auto set:sets) if(set) vkDestroyDescriptorSetLayout(device,set,nullptr);
        if(sampler) vkDestroySampler(device,sampler,nullptr);
        for(auto pass:{geometry,shade,combined}) if(pass) vkDestroyRenderPass(device,pass,nullptr);
    }

    void createPasses();
    void initialize(const Setup& setup);
    Frame& frame(const Target& target);
    VkPipeline pipeline(const VkGraphicsPipelineCreateInfo& info) const;
    void consumer(VkCommandBuffer,Frame&,unsigned,const std::array<float,4>&);
    void beginDynamic(VkCommandBuffer, const Target&, Frame&, const LocalReadHandoff&);
    void endDynamic(VkCommandBuffer, const Target&, Frame&, const LocalReadHandoff&, const std::array<float,4>&);
};

void VulkanLocalReadPass::Impl::createPasses() {
    // R, D, N, mask use the same order as the material renderer. HDR output is last.
    std::array<VkAttachmentDescription,5> attachments{};
    const std::array<VkFormat,5> order{formats[0],depthFormat,formats[1],formats[2],formats[3]};
    for(unsigned i=0;i<order.size();++i) {
        auto& a=attachments[i];
        a.format=order[i];
        a.samples=VK_SAMPLE_COUNT_1_BIT;
        a.loadOp=i==4?VK_ATTACHMENT_LOAD_OP_DONT_CARE:VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp=i==1 && stencil?VK_ATTACHMENT_LOAD_OP_CLEAR:VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout=i==1?readableZ:readable;
    }
    const VkAttachmentReference z{1,zLayout}, output{4,hdrLayout}, single{0,hdrLayout};
    const VkAttachmentReference colors[]={{0,hdrLayout},{2,hdrLayout},{3,hdrLayout}};
    const VkAttachmentReference inputs[]={{0,readable},{2,readable}};
    const unsigned preserved[]={1,3};
    VkSubpassDescription sub[2]{};
    sub[0].pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub[0].colorAttachmentCount=3;
    sub[0].pColorAttachments=colors;
    sub[0].pDepthStencilAttachment=&z;
    sub[1].pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub[1].colorAttachmentCount=1;
    sub[1].pColorAttachments=&single;
    VkSubpassDependency dep[]={
        {VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,colorOut|depthTests,
            VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,
            colorWrite|depthWrite|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,colorOut|depthTests,fragment|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            colorWrite|depthWrite,VK_ACCESS_SHADER_READ_BIT,0},
        localReadDependency(LocalReadSync::SubpassDependency, 0, 1),
        {1,VK_SUBPASS_EXTERNAL,colorOut|fragment,fragment|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            colorWrite|VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,VK_ACCESS_SHADER_READ_BIT,0}
    };
    VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    pass.attachmentCount=4; pass.pAttachments=attachments.data();
    pass.subpassCount=1; pass.pSubpasses=sub;
    pass.dependencyCount=2; pass.pDependencies=dep;
    // The graph publishes both colors to the second pass through explicit
    // image barriers. The other outputs retain their implicit final layouts.
    attachments[0].finalLayout=attachments[2].finalLayout=hdrLayout;
    vkCheck(vkCreateRenderPass(device,&pass,nullptr,&geometry),"create sampled material pass");
    attachments[0].finalLayout=attachments[2].finalLayout=readable;
    pass.attachmentCount=1; pass.pAttachments=attachments.data()+4;
    pass.pSubpasses=&sub[1];
    vkCheck(vkCreateRenderPass(device,&pass,nullptr,&shade),"create sampled lighting pass");
    attachments[0].storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    sub[1].pColorAttachments=&output;
    sub[1].inputAttachmentCount=2; sub[1].pInputAttachments=inputs;
    sub[1].preserveAttachmentCount=2; sub[1].pPreserveAttachments=preserved;
    pass.attachmentCount=5; pass.pAttachments=attachments.data();
    pass.subpassCount=2; pass.pSubpasses=sub;
    pass.dependencyCount=4;
    vkCheck(vkCreateRenderPass(device,&pass,nullptr,&combined),"create input attachment pass");
}

// Pipeline creation is protected by the same cache checkpoint lock as normal RHI work.
VkPipeline VulkanLocalReadPass::Impl::pipeline(const VkGraphicsPipelineCreateInfo& info) const {
    std::shared_lock<std::shared_mutex> lock(rhi.checkpointMutex_,std::defer_lock);
    if(rhi.checkpointOwner_) lock.lock();
    auto annotated=info;
    VkPipelineCreationFeedback feedback{};
    VkPipelineCreationFeedbackCreateInfo report{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
    if(rhi.cacheFeedbackEnabled_) {
        report.pPipelineCreationFeedback=&feedback;
        report.pNext=const_cast<void*>(info.pNext);
        annotated.pNext=&report;
    }
    VkPipeline result{};
    const auto start = std::chrono::steady_clock::now();
    vkCheck(vkCreateGraphicsPipelines(device,cache,1,&annotated,nullptr,&result),"create local read pipeline");
    rhi.notePipelineCache(feedback, VulkanRhi::Creation::LocalRead, start);
    if(rhi.checkpointOwner_) {
        lock.unlock();
        rhi.checkpointAfterMiss(feedback);
    }
    return result;
}

void VulkanLocalReadPass::Impl::initialize(const Setup& s) {
    if(!s.frameSlots) throw std::invalid_argument("Local reads require in-flight frame slots");
    if(dynamic) {
        setLocations=reinterpret_cast<PFN_vkCmdSetRenderingAttachmentLocationsKHR>(
            vkGetDeviceProcAddr(device,"vkCmdSetRenderingAttachmentLocationsKHR"));
        setIndices=reinterpret_cast<PFN_vkCmdSetRenderingInputAttachmentIndicesKHR>(
            vkGetDeviceProcAddr(device,"vkCmdSetRenderingInputAttachmentIndicesKHR"));
        if(!setLocations || !setIndices || !rhi.dynamicRendering_.begin || !rhi.dynamicRendering_.end)
            throw std::runtime_error("Incomplete dynamic local read device dispatch");
    }
    createPasses();

    unsigned count=0;
    vkGetPhysicalDeviceQueueFamilyProperties(rhi.physicalDevice_,&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(rhi.physicalDevice_,&count,families.data());
    const auto bits=families.at(s.queueFamily).timestampValidBits;
    if(bits) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(rhi.physicalDevice_,&properties);
        tickMs=properties.limits.timestampPeriod*1e-6;
        tickMask=UINT64_MAX>>(64-bits);
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryCount=s.frameSlots*2;
        info.queryType=VK_QUERY_TYPE_TIMESTAMP;
        vkCheck(vkCreateQueryPool(device,&info,nullptr,&queries),"create local read timestamps");
    }
    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.addressModeU=samplerInfo.addressModeV=samplerInfo.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCheck(vkCreateSampler(device,&samplerInfo,nullptr,&sampler),"create material input sampler");
    for(unsigned i=0;i<2;++i) {
        VkDescriptorSetLayoutBinding b[2]{};
        for(unsigned j=0;j<2;++j) {
            b[j].binding=j;
            b[j].descriptorType=i?VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            b[j].stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
            b[j].descriptorCount=1;
        }
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set.bindingCount=2; set.pBindings=b;
        vkCheck(vkCreateDescriptorSetLayout(device,&set,nullptr,&sets[i]),"create material input layout");
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT,0,4*sizeof(float)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount=1; layout.pSetLayouts=&sets[i];
        layout.pushConstantRangeCount=1; layout.pPushConstantRanges=&range;
        vkCheck(vkCreatePipelineLayout(device,&layout,nullptr,&layouts[i]),"create lighting layout");
    }

    for(unsigned i=0;i<(dynamic?3U:2U);++i) {
        Shaders shaders{rhi};
        shaders.vertex=rhi.createShaderModule(s.vertex);
        shaders.fragment=rhi.createShaderModule(s.fragments[i]);
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(auto& stage:stages) {
            stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage.pName="main";
        }
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT; stages[0].module=shaders.vertex;
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module=shaders.fragment;
        VkPipelineVertexInputStateCreateInfo vertices{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount=viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo z{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState writes[4]{};
        writes[i==2?3:0].colorWriteMask=0xf;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=i==2?4:1; blend.pAttachments=writes;
        const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo state{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        state.dynamicStateCount=2; state.pDynamicStates=states;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount=2; info.pStages=stages;
        info.pVertexInputState=&vertices; info.pInputAssemblyState=&assembly;
        info.pViewportState=&viewport; info.pRasterizationState=&raster;
        info.pMultisampleState=&ms; info.pDepthStencilState=&z;
        info.pColorBlendState=&blend; info.pDynamicState=&state;
        info.layout=layouts[i!=0];
        info.renderPass=i?combined:shade; info.subpass=i?1:0;
        Mapping mapping(formats,depthFormat,stencil);
        if(i==2) mapping.attach(info);
        consumers[i]=pipeline(info);
    }
}

VulkanLocalReadPass::VulkanLocalReadPass(VulkanRhi& rhi,const Setup& s)
    :impl_(std::make_unique<Impl>(rhi,s)) {
    impl_->initialize(s);
    std::unique_lock<std::shared_mutex> lock(rhi.localMutex_);
    rhi.localPasses_.emplace(impl_->geometry,this);
}

VulkanLocalReadPass::~VulkanLocalReadPass() {
    std::unique_lock<std::shared_mutex> lock(impl_->rhi.localMutex_);
    impl_->rhi.localPasses_.erase(impl_->geometry);
}

VkRenderPass VulkanLocalReadPass::materialPass() const noexcept {return impl_->geometry;}
void VulkanLocalReadPass::releaseTargets() {
    impl_->frames.clear();
    for(auto& slot:impl_->pending) slot={};
}

void VulkanLocalReadPass::prepareVariants(VkPipeline base,const VkGraphicsPipelineCreateInfo& source) {
    auto& v=*impl_;
    // Clone the live material state before the original shader modules are released.
    // Never retain pointers into a caller's VkGraphicsPipelineCreateInfo.
    VkGraphicsPipelineCreateInfo info=source;
    info.pNext=nullptr;
    info.renderPass=v.combined;
    const auto save=[&](Variants& table) {
        const auto value=v.pipeline(info);
        try {
            const std::lock_guard<std::mutex> lock(v.variantMutex);
            auto& slot=table[base];
            if(slot) vkDestroyPipeline(v.device,slot,nullptr);
            slot=value;
        } catch (...) {
            vkDestroyPipeline(v.device,value,nullptr);
            throw;
        }
    };
    save(v.subpassVariants);
    if(!v.dynamic) return;
    Mapping mapping(v.formats,v.depthFormat,v.stencil);
    mapping.attach(info);
    auto blend=*info.pColorBlendState;
    if(blend.attachmentCount!=3) throw std::logic_error("Unexpected material attachment count");
    VkPipelineColorBlendAttachmentState attachments[4]{};
    std::copy_n(blend.pAttachments,3,attachments);
    blend.attachmentCount=4; blend.pAttachments=attachments;
    info.pColorBlendState=&blend;
    save(v.dynamicVariants);
}

VulkanLocalReadPass::Impl::Frame& VulkanLocalReadPass::Impl::frame(const Target& target) {
    if(!target.depthView || !target.depth || !target.extent.width || !target.extent.height ||
            std::any_of(target.views.begin(),target.views.end(),[](VkImageView v){return !v;}))
        throw std::invalid_argument("Material lighting needs single-sample color, normal, display mask and depth views");
    auto& slot=frames[target.views[0]];
    if(slot) {
        if(slot->hostViews!=target.views || slot->depth!=target.depthView ||
                slot->extent.width!=target.extent.width || slot->extent.height!=target.extent.height)
            throw std::logic_error("Retire local read targets before replacing scene attachments");
        return *slot;
    }
    auto candidate=std::make_unique<Frame>(rhi,device);
    auto& f=*candidate;
    f.extent=target.extent;
    f.hostViews=target.views;
    f.depth=target.depthView;
    f.radiance=rhi.allocator_->createImage2D(f.extent.width,f.extent.height,formats[0],
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT);
    f.view=rhi.createImageView(f.radiance.image,formats[0],VK_IMAGE_ASPECT_COLOR_BIT,1);
    const VkImageView views[]={f.view,f.depth,target.views[1],target.views[2],target.views[0]};
    const auto framebuffer=[&](VkRenderPass pass,const VkImageView* from,unsigned count,VkFramebuffer& fb) {
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass=pass; info.attachmentCount=count; info.pAttachments=from;
        info.width=f.extent.width; info.height=f.extent.height; info.layers=1;
        vkCheck(vkCreateFramebuffer(device,&info,nullptr,&fb),"create local framebuffer");
    };
    framebuffer(geometry,views,4,f.first);
    framebuffer(shade,views+4,1,f.second);
    framebuffer(combined,views,5,f.pair);
    const VkDescriptorPoolSize ranges[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},
                                         {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,4}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.poolSizeCount=2; pool.pPoolSizes=ranges; pool.maxSets=3;
    vkCheck(vkCreateDescriptorPool(device,&pool,nullptr,&f.pool),"create local input pool");
    const VkDescriptorSetLayout order[]={sets[0],sets[1],sets[1]};
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=f.pool; alloc.pSetLayouts=order;
    alloc.descriptorSetCount=dynamic?3:2;
    vkCheck(vkAllocateDescriptorSets(device,&alloc,f.input.data()),"allocate local input sets");
    for(unsigned i=0;i<alloc.descriptorSetCount;++i) {
        for(unsigned j=0;j<2;++j) {
            VkDescriptorImageInfo binding{i?VK_NULL_HANDLE:sampler,j?target.views[1]:f.view,i==2?local:readable};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet=f.input[i];
            write.dstBinding=j;
            write.descriptorCount=1;
            write.descriptorType=i?VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo=&binding;
            vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        }
    }
    slot=std::move(candidate);
    return *slot;
}

void VulkanLocalReadPass::Impl::consumer(VkCommandBuffer cmd,Frame& frame,unsigned mode,
                                         const std::array<float,4>& controls) {
    const VkViewport viewport{0,0,float(frame.extent.width),float(frame.extent.height),0,1};
    const VkRect2D scissor{{0,0},frame.extent};
    vkCmdSetViewport(cmd,0,1,&viewport);
    vkCmdSetScissor(cmd,0,1,&scissor);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,consumers[mode]);
    auto layout=layouts[mode!=0];
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&frame.input[mode],0,nullptr);
    vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(controls),controls.data());
    vkCmdDraw(cmd,3,1,0,0);
}

void VulkanLocalReadPass::Impl::beginDynamic(VkCommandBuffer cmd,const Target& target,Frame& f,
                                              const LocalReadHandoff& handoff) {
    const VkImage images[]={f.radiance.image,target.images[1],target.images[2],target.images[0]};
    const VkImageView views[]={f.view,target.views[1],target.views[2],target.views[0]};
    const VkImageAspectFlags aspects=VK_IMAGE_ASPECT_DEPTH_BIT|(stencil?VK_IMAGE_ASPECT_STENCIL_BIT:0);
    const VkAccessFlags prior=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    VkImageMemoryBarrier before[5]{};
    VkRenderingAttachmentInfo colors[4]{};
    for(unsigned i=0;i<4;++i) {
        const auto layout=i<2?local:hdrLayout;
        before[i]=changeLayout(images[i],VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,layout,
            prior,colorWrite|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
        auto& color=colors[i];
        color.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView=views[i];
        color.imageLayout=layout;
        color.loadOp=i==3?VK_ATTACHMENT_LOAD_OP_DONT_CARE:VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp=i?VK_ATTACHMENT_STORE_OP_STORE:VK_ATTACHMENT_STORE_OP_DONT_CARE;
        if(i!=3) color.clearValue=target.clear[i?i+1:0];
    }
    before[4]=changeLayout(target.depth,aspects,VK_IMAGE_LAYOUT_UNDEFINED,zLayout,prior,
        depthWrite|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,colorOut|depthTests,0,
        0,nullptr,0,nullptr,5,before);
    VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    z.imageView=target.depthView; z.imageLayout=zLayout;
    z.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; z.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    z.clearValue=target.clear[1];
    auto stencilInfo=z;
    stencilInfo.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea.extent=f.extent;
    rendering.layerCount=1;
    rendering.colorAttachmentCount=4;
    rendering.pColorAttachments=colors;
    rendering.pDepthAttachment=&z;
    rendering.pStencilAttachment=stencil?&stencilInfo:nullptr;
    rhi.dynamicRendering_.begin(cmd,&rendering);
    Mapping mapping(formats,depthFormat,stencil);
    mapping.indices.fill(unused);
    for (const auto& input : handoff.inputs) mapping.indices[input.location] = input.inputIndex;
    setLocations(cmd,&mapping.outputs);
    setIndices(cmd,&mapping.inputs);
}

void VulkanLocalReadPass::Impl::endDynamic(VkCommandBuffer cmd,const Target& target,Frame& f,
                                            const LocalReadHandoff& handoff,const std::array<float,4>& controls) {
    const auto& dep = handoff.dependency;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask=dep.srcAccessMask;
    barrier.dstAccessMask=dep.dstAccessMask;
    vkCmdPipelineBarrier(cmd,dep.srcStageMask,dep.dstStageMask,dep.dependencyFlags,1,&barrier,0,nullptr,0,nullptr);
    consumer(cmd,f,2,controls);
    rhi.dynamicRendering_.end(cmd);
    const VkImageAspectFlags aspects=VK_IMAGE_ASPECT_DEPTH_BIT|(stencil?VK_IMAGE_ASPECT_STENCIL_BIT:0);
    VkImageMemoryBarrier after[4]{};
    for(unsigned i=0;i<3;++i)
        after[i]=changeLayout(target.images[i],VK_IMAGE_ASPECT_COLOR_BIT,i==1?local:hdrLayout,readable,
            colorWrite|(i==1?VK_ACCESS_INPUT_ATTACHMENT_READ_BIT:0),VK_ACCESS_SHADER_READ_BIT);
    after[3]=changeLayout(target.depth,aspects,zLayout,readableZ,depthWrite,VK_ACCESS_SHADER_READ_BIT);
    vkCmdPipelineBarrier(cmd,colorOut|depthTests|fragment,fragment|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,0,nullptr,0,nullptr,4,after);
}

VkImage VulkanLocalReadPass::radiance(const Target& target) {
    return impl_->frame(target).radiance.image;
}

void VulkanLocalReadPass::retire(unsigned slot, LocalReadReport& report) {
    auto& v = *impl_;
    auto& last = v.pending.at(slot);
    if (!last.serial) return;
    if (v.queries) {
        std::uint64_t ticks[2]{};
        const auto result = vkGetQueryPoolResults(v.device, v.queries, slot * 2, 2, sizeof(ticks), ticks,
                                                   sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT);
        if (result == VK_SUCCESS) {
            last.gpuMs = ((ticks[1] - ticks[0]) & v.tickMask) * v.tickMs;
            last.hasTimestamp = true;
        } else if (result != VK_NOT_READY) vkCheck(result, "read retired local timestamps");
    }
    report.complete = last;
    last = {};
}

static LocalReadPath pathFor(LocalReadSync sync) {
    switch (sync) {
    case LocalReadSync::ExternalBarrier: return LocalReadPath::Sampled;
    case LocalReadSync::SubpassDependency: return LocalReadPath::Subpass;
    case LocalReadSync::LocalReadByRegion: return LocalReadPath::Dynamic;
    }
    throw std::invalid_argument("Unknown local-read synchronization type");
}

void VulkanLocalReadPass::recordMaterial(ICommandRecorder& commands,Recording& recording,
                                         const LocalReadHandoff& handoff,const Draw& draw) {
    const auto& target=recording.target;
    auto* report=recording.report;
    const auto path=pathFor(handoff.sync);
    auto& v=*impl_;
    const auto index=static_cast<unsigned>(path);
    if(recording.primary || !draw || (path==LocalReadPath::Dynamic && !v.dynamic) ||
        handoff.inputs.size()!=2 || handoff.inputs[0].location!=0 || handoff.inputs[1].location!=1 ||
        handoff.inputs[0].inputIndex!=0 || handoff.inputs[1].inputIndex!=1)
        throw std::invalid_argument("Incompatible local-read scope or input mapping");
    const auto expected=localReadDependency(handoff.sync,0,1);
    const auto& dep=handoff.dependency;
    if(dep.srcSubpass!=0 || dep.dstSubpass!=1 || dep.srcStageMask!=expected.srcStageMask ||
       dep.dstStageMask!=expected.dstStageMask || dep.srcAccessMask!=expected.srcAccessMask ||
       dep.dstAccessMask!=expected.dstAccessMask || dep.dependencyFlags!=expected.dependencyFlags)
        throw std::invalid_argument("Local dependency does not match the pipeline");
    auto& primary=dynamic_cast<VulkanCommandRecorder&>(commands);
    auto cmd=primary.commandBuffer_;
    auto& f=v.frame(target);
    const auto first=target.slot*2;
    if (report) retire(target.slot, *report);
    else v.pending.at(target.slot) = {};
    VulkanCommandRecorder inlineCommands(cmd,false,v.rhi.dynamicRendering_);
    if(path==LocalReadPath::Subpass) inlineCommands.localPipelines_=&v.subpassVariants;
    if(path==LocalReadPath::Dynamic) inlineCommands.localPipelines_=&v.dynamicVariants;
    if(report && v.queries) {
        vkCmdResetQueryPool(cmd,v.queries,first,2);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,v.queries,first);
    }
    recording.primary=cmd;
    recording.start=std::chrono::steady_clock::now();
    if(path==LocalReadPath::Dynamic) {
        v.beginDynamic(cmd,target,f,handoff);
    } else {
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass=index?v.combined:v.geometry;
        pass.framebuffer=index?f.pair:f.first;
        pass.renderArea.extent=f.extent;
        pass.clearValueCount=4; pass.pClearValues=target.clear.data();
        vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
    }
    draw(inlineCommands);
    if(path==LocalReadPath::Sampled) vkCmdEndRenderPass(cmd);
}

void VulkanLocalReadPass::recordLighting(ICommandRecorder& commands,Recording& recording,
                                         const LocalReadHandoff& handoff,const std::array<float,4>& controls) {
    auto& primary=dynamic_cast<VulkanCommandRecorder&>(commands);
    const auto cmd=primary.commandBuffer_;
    if(!recording.primary || recording.primary!=cmd)
        throw std::logic_error("Local lighting requires a matching material scope");
    const auto& target=recording.target;
    auto& v=*impl_;
    auto& f=v.frame(target);
    const auto path=pathFor(handoff.sync);
    const auto index=static_cast<unsigned>(path);
    auto* report=recording.report;
    const auto first=target.slot*2;
    auto& last=v.pending.at(target.slot);
    if(path==LocalReadPath::Dynamic) {
        v.endDynamic(cmd,target,f,handoff,controls);
    } else {
        if(path==LocalReadPath::Subpass) {
            vkCmdNextSubpass(cmd,VK_SUBPASS_CONTENTS_INLINE);
        } else {
            VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            pass.renderArea.extent=f.extent;
            pass.renderPass=v.shade; pass.framebuffer=f.second;
            pass.clearValueCount=0; pass.pClearValues=nullptr;
            vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        }
        v.consumer(cmd,f,index,controls);
        vkCmdEndRenderPass(cmd);
    }
    const auto end=std::chrono::steady_clock::now();
    recording.primary=VK_NULL_HANDLE;
    if(report && v.queries)
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,v.queries,first+1);
    primary.invalidatePipelineBindings();
    if(report) {
        last.serial=++report->recorded;
        last.path=path;
        last.width=f.extent.width; last.height=f.extent.height;
        last.cpuMs=std::chrono::duration<double,std::milli>(end-recording.start).count();
        ++report->draws[index];
        report->active=path;
        report->dynamicSupported=v.dynamic;
    }
}

}  // namespace azurerender::rhi
