#include "SceneMultisampling.hpp"
#include "render/FullscreenTriangle.hpp"
#include <algorithm>
#include <stdexcept>
namespace azurerender {
// This single-subpass producer always has the same attachment order, layouts
// and external dependency. Keep the exact native pass only for its own profile.
struct SceneSamplePass final {
    SceneSamplePass(rhi::IRhi& rhi, const rhi::RenderPassDesc& desc, SceneSecondaryResolve policy, bool packed)
        : device(rhi), description(std::make_shared<const rhi::RenderPassDesc>(desc)),
          resolve(policy), receivers(packed), handle(rhi.createRenderPass(desc)) {}
    SceneSamplePass(const SceneSamplePass&) = delete;
    SceneSamplePass& operator=(const SceneSamplePass&) = delete;
    ~SceneSamplePass() { device.destroyRenderPass(handle); }

    bool matches(const rhi::IRhi& rhi, const rhi::RenderPassDesc& desc,
                 SceneSecondaryResolve policy, bool packed) const noexcept {
        if (&rhi != &device || policy != resolve || packed != receivers ||
            desc.attachments.size() != description->attachments.size()) return false;
        for (std::size_t i = 0; i < desc.attachments.size(); ++i) {
            const auto& previous = description->attachments[i];
            const auto& next = desc.attachments[i];
            if (next.format != previous.format || next.samples != previous.samples ||
                next.clearStencil != previous.clearStencil) return false;
        }
        return true;
    }
    rhi::IRhi& device;
    std::shared_ptr<const rhi::RenderPassDesc> description;
    SceneSecondaryResolve resolve;
    bool receivers;
    VkRenderPass handle;
};

VkRenderPass SceneMultisampling::renderPass() const noexcept { return sourcePass_->handle; }
const std::shared_ptr<const rhi::RenderPassDesc>& SceneMultisampling::sourceDescription() const noexcept {
    return sourcePass_->description;
}

// One HDR/depth pair per in-flight slot. Views, framebuffers and extra
// attachments belong to the individual passes. Neither pass borrows the
// lifetime of the other pass's views.
struct SceneSampleAttachments final {
    SceneSampleAttachments(rhi::IRhi& rhi, rhi::IGpuAllocator& allocator,
                           VkExtent2D extent, VkFormat depth, VkSampleCountFlagBits samples,
                           std::uint32_t slots)
        : device(&rhi), memory(allocator), size(extent), format(depth), count(samples), frames(slots) {}
    SceneSampleAttachments(const SceneSampleAttachments&) = delete;
    SceneSampleAttachments& operator=(const SceneSampleAttachments&) = delete;
    ~SceneSampleAttachments() {
        for (auto& frame : frames)
            for (auto& texture : frame)
                if (texture.image) memory.destroyImage(texture);
    }
    const rhi::IRhi* device;
    rhi::IGpuAllocator& memory;
    VkExtent2D size;
    VkFormat format;
    VkSampleCountFlagBits count;
    std::vector<std::array<rhi::GpuImage, 2>> frames;
    std::uint64_t allocated = 0;
};

std::uint64_t SceneMultisampling::reusedByteSize() const noexcept {
    return reused_ ? pair_->allocated : 0;
}

SceneMultisampling::SceneMultisampling(rhi::IRhi& rhi,rhi::IGpuAllocator& allocator,VkExtent2D extent,VkFormat depth,VkFormat secondary,
    SceneSecondaryResolve policy,std::uint32_t slots,std::vector<SceneMultisampleDestination> destinations,const std::string& shaders,
    bool packSnapshotReceivers, VkSampleCountFlagBits samples, std::shared_ptr<SceneSampleAttachments> reuse,
    SourcePassLease previousPass)
    :samples_(samples),rhi_(rhi),allocator_(allocator),extent_(extent),secondaryResolve_(policy),packSnapshotReceivers_(packSnapshotReceivers),destinations_(std::move(destinations)){
    const std::array<VkFormat,4> formats{VK_FORMAT_R16G16B16A16_SFLOAT,depth,secondary,VK_FORMAT_R8_UNORM};
    if(!destinations_.empty()&&(destinations_[0].images[3]||destinations_[0].views[3]))attachmentCount_=4;
    if(samples_!=VK_SAMPLE_COUNT_2_BIT&&samples_!=VK_SAMPLE_COUNT_4_BIT)
        throw std::invalid_argument("Scene multisampling requires two or four samples");
    const bool stencil=depth==VK_FORMAT_D32_SFLOAT_S8_UINT||depth==VK_FORMAT_D24_UNORM_S8_UINT;
    const auto depthBytes=depth==VK_FORMAT_D32_SFLOAT_S8_UINT?8U:4U;
    const auto pixels=std::uint64_t(extent.width)*extent.height;
    const auto secondaryBytes=secondary==VK_FORMAT_R32G32B32A32_SFLOAT?16U:4U;
    const auto bytesPerPixel=std::uint64_t(8+depthBytes+secondaryBytes+(hasDisplayMask()?1:0))*samples_*slots;
    if(!extent.width||!extent.height||!slots||slots>2||pixels>kMaximumBytes/bytesPerPixel
        ||destinations_.empty()||destinations_.size()>UINT32_MAX
        ||(!stencil&&depth!=VK_FORMAT_D32_SFLOAT)||(secondary!=VK_FORMAT_R8G8B8A8_UNORM&&secondary!=VK_FORMAT_R32_SFLOAT&&secondary!=VK_FORMAT_R32G32B32A32_SFLOAT)
        ||(policy!=SceneSecondaryResolve::Average&&policy!=SceneSecondaryResolve::Minimum&&policy!=SceneSecondaryResolve::MinimumDepthSample)
        ||(packSnapshotReceivers_&&(policy==SceneSecondaryResolve::Average||hasDisplayMask()))
        ||(policy==SceneSecondaryResolve::Minimum&&secondary!=VK_FORMAT_R32_SFLOAT)
        ||(policy==SceneSecondaryResolve::MinimumDepthSample&&secondary!=VK_FORMAT_R32G32B32A32_SFLOAT))
        throw std::invalid_argument("Scene multisampling requires bounded multisample targets and supported resolve formats");
    for(const auto& destination:destinations_){
      if(bool(destination.images[3])!=hasDisplayMask()||bool(destination.views[3])!=hasDisplayMask())
        throw std::invalid_argument("Multisample display destinations must share their attachment contract");
      for(unsigned i=0;i<attachmentCount_;++i){
        if(!destination.images[i]||!destination.views[i])throw std::invalid_argument("Missing multisample destination image or view");
        for(unsigned j=0;j<i;++j)if(destination.images[i]==destination.images[j]||destination.views[i]==destination.views[j])
            throw std::invalid_argument("Scene destination attachments must be distinct");
      }
    }
    for(unsigned i=0;i<attachmentCount_;++i){const auto usage=VK_IMAGE_USAGE_SAMPLED_BIT|(i==1?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        if(!(rhi_.imageSampleCounts(formats[i],usage)&samples_)||!rhi_.supportsSampledImage(formats[i],false))
            throw std::runtime_error("Scene format lacks requested multisample attachment and sampled-image support");}
    bytes_=pixels*bytesPerPixel;
    if (reuse) {
        if (!packSnapshotReceivers_ || reuse->device != &rhi_ || &reuse->memory != &allocator_ ||
            reuse->size.width != extent.width || reuse->size.height != extent.height ||
            reuse->format != depth || reuse->count != samples_ || reuse->frames.size() != slots)
            throw std::invalid_argument("Snapshot reuse requires matching device, format, extent, samples and slots");
        for (const auto& target : destinations_)
            for (const auto& frame : reuse->frames)
                for (const auto& texture : frame)
                    if (std::find(target.images.begin(), target.images.end(), texture.image) != target.images.end())
                        throw std::invalid_argument("Snapshot destination overlaps the shared sample images");
        reused_ = true;
        pair_ = std::move(reuse);
    }
    try{
        rhi::RenderPassDesc pass;pass.depthAttachment=1;pass.externalReadDependency=true;
        for(unsigned i=0;i<attachmentCount_;++i)pass.attachments.push_back({formats[i],VK_IMAGE_LAYOUT_UNDEFINED,
            i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,i==1,false,samples_});
        pass.attachments[1].clearStencil=stencil&&!packSnapshotReceivers_;
        if (previousPass && previousPass->matches(rhi_, pass, policy, packSnapshotReceivers_))
            sourcePass_ = std::move(previousPass);
        else
            sourcePass_ = std::make_shared<SceneSamplePass>(rhi_, pass, policy, packSnapshotReceivers_);
        // Stencil is consumed by ordered geometry within the source pass.
        pass.attachments[1].clearStencil=false;
        for(auto& attachment:pass.attachments)attachment.samples=VK_SAMPLE_COUNT_1_BIT;
        resolvePass_=rhi_.createRenderPass(pass);
        const auto priorBytes=allocator_.statistics().liveImageBytes;
        if (!pair_) pair_ = std::make_shared<SceneSampleAttachments>(rhi_, allocator_, extent, depth, samples_, slots);
        sources_.resize(slots);
        for (unsigned slot = 0; slot < slots; ++slot) {
            auto& source = sources_[slot];
            const auto beforePair = allocator_.statistics().liveImageBytes;
            for (unsigned i = 0; i < attachmentCount_; ++i) {
                auto& storage = i < 2 ? pair_->frames[slot][i] : source.extras[i - 2];
                if (i >= 2 || !reused_) {
                    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
                    image.imageType = VK_IMAGE_TYPE_2D;
                    image.extent = {extent.width, extent.height, 1};
                    image.format = formats[i];
                    image.mipLevels = image.arrayLayers = 1;
                    image.samples = samples_;
                    image.tiling = VK_IMAGE_TILING_OPTIMAL;
                    image.usage = VK_IMAGE_USAGE_SAMPLED_BIT |
                        (i == 1 ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
                    storage = allocator_.createImage(image, false);
                    if (i == 1) pair_->allocated += allocator_.statistics().liveImageBytes - beforePair;
                }
                source.images[i] = storage.image;
                source.views[i] = rhi_.createImageView(storage.image, formats[i],
                    i == 1 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 1);
            }
            auto attachments=source.views;
            if(stencil){
                source.depthStencil=rhi_.createImageView(source.images[1],depth,
                    VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT,1);
                attachments[1]=source.depthStencil;
            }
            source.framebuffer=rhi_.createFramebuffer({renderPass(),{attachments.begin(),attachments.begin()+attachmentCount_},extent.width,extent.height});
        }
        allocatedBytes_=allocator_.statistics().liveImageBytes-priorBytes;
        if(allocatedBytes_>kMaximumBytes)throw std::runtime_error("Scene multisample allocation exceeds view budget");
        outputs_.reserve(destinations_.size());
        for(const auto& destination:destinations_)outputs_.push_back(rhi_.createFramebuffer({resolvePass_,{destination.views.begin(),destination.views.begin()+attachmentCount_},extent.width,extent.height}));
        rhi::SamplerDesc sampling;sampling.filter=VK_FILTER_NEAREST;sampling.maxLod=0;sampling.mipmapLinear=false;
        sampler_=rhi_.createSampler(sampling);
        descriptors_=rhi_.createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},{2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}});
        pool_=rhi_.createDescriptorPool({{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,slots*4}},slots});
        sets_=rhi_.allocateDescriptorSets(pool_,descriptors_,slots);
        for(unsigned slot=0;slot<slots;++slot)for(unsigned i=0;i<3;++i)
            rhi_.writeDescriptorImage({sets_[slot],i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,sources_[slot].views[i],sampler_,
                i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        for(unsigned slot=0;slot<slots;++slot)
            rhi_.writeDescriptorImage({sets_[slot],3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                sources_[slot].views[hasDisplayMask()?3:0],sampler_,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(std::uint32_t)};
        layout_=rhi_.createPipelineLayout(descriptors_,&push);
        const FullscreenTriangle triangle(rhi_, std::filesystem::u8path(shaders));
        auto resolve = triangle.target(layout_, resolvePass_, attachmentCount_ - 1);
        resolve.depthTest = resolve.depthWrite = true;
        resolve.depthCompare = VK_COMPARE_OP_ALWAYS;
        const char* shader = hasDisplayMask() ? "scene_multisample_display_resolve.frag.spv"
                                               : "scene_multisample_resolve.frag.spv";
        pipeline_ = triangle.create(shader, resolve);
    } catch (...) {
        reset();
        throw;
    }
}
SceneMultisampling::~SceneMultisampling(){reset();}
void SceneMultisampling::reset() noexcept{
    if(pipeline_)rhi_.destroyPipeline(pipeline_);if(layout_)rhi_.destroyPipelineLayout(layout_);
    if(pool_)rhi_.destroyDescriptorPool(pool_);if(descriptors_)rhi_.destroyDescriptorSetLayout(descriptors_);if(sampler_)rhi_.destroySampler(sampler_);
    for(auto framebuffer:outputs_)if(framebuffer)rhi_.destroyFramebuffer(framebuffer);
    for(auto& source:sources_){if(source.framebuffer)rhi_.destroyFramebuffer(source.framebuffer);for(auto view:source.views)if(view)rhi_.destroyImageView(view);
        if(source.depthStencil)rhi_.destroyImageView(source.depthStencil);
        for (auto& image : source.extras) if (image.image) allocator_.destroyImage(image);
    }
    pair_.reset();
    if(resolvePass_)rhi_.destroyRenderPass(resolvePass_);
    sourcePass_.reset();
}
std::array<RenderGraph::ResourceId, 3> SceneMultisampling::importSources(
    RenderGraph& graph, std::uint32_t slot, const std::string& name,
    std::optional<std::array<RenderGraph::ResourceId, 2>> primary) const {
    const auto& source = sources_.at(slot);
    std::array<RenderGraph::ResourceId, 3> result{};
    if (reused_ != primary.has_value())
        throw std::invalid_argument("Snapshot reuse must preserve the primary graph resources");
    for (unsigned i = 0; i < 3; ++i) {
        rhi::ImageBarrierDesc initial;
        initial.image = source.images[i];
        initial.aspectMask = i == 1 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        if (i == 1 && source.depthStencil) initial.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
        if (primary && i < 2) {
            // Use the same graph ids for the snapshot write, resolve read,
            // and the next full clear. Do not import the same VkImage twice.
            const auto id = (*primary)[i];
            if (id >= graph.resources().size() || graph.resources()[id].initial.image != initial.image ||
                graph.resources()[id].initial.aspectMask != initial.aspectMask)
                throw std::invalid_argument("Mismatched primary attachment or frame slot");
            for (const auto& pass : graph.passes()) {
                if (std::find(pass.writes.begin(), pass.writes.end(), id) != pass.writes.end())
                    throw std::logic_error("A shared snapshot must precede the primary attachment producer");
            }
            result[i] = id;
        } else {
            result[i] = graph.importImage(name + "-" + std::to_string(i), initial, source.views[i]);
        }
    }
    return result;
}
void SceneMultisampling::recordResolveDraw(rhi::ICommandRecorder& commands,std::uint32_t slot) const{
    commands.setViewport(float(extent_.width),float(extent_.height));commands.setScissor(extent_);commands.bindPipeline(pipeline_);
    commands.bindDescriptorSet(layout_,sets_.at(slot));const auto policy=static_cast<std::uint32_t>(secondaryResolve_)
        |(hasDisplayMask()?256U:0U)|(packSnapshotReceivers_?512U:0U);
    commands.pushConstants(layout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,&policy,sizeof(policy));commands.draw(3);
}
void SceneMultisampling::recordResolve(rhi::ICommandRecorder& commands,std::uint32_t slot,std::uint32_t destination) const{
    (void)sets_.at(slot);const auto framebuffer=outputs_.at(destination);
    rhi::RenderPassBeginDesc begin;begin.renderPass=resolvePass_;begin.framebuffer=framebuffer;begin.extent=extent_;
    begin.clearValues.resize(attachmentCount_);begin.clearValues[1].depthStencil={1,0};
    if(hasDisplayMask())begin.clearValues[3].color.float32[0]=1;
    commands.beginRenderPass(begin);recordResolveDraw(commands,slot);commands.endRenderPass();
}
void SceneMultisampling::schedule(RenderGraph& graph,std::uint32_t slot,std::uint32_t destination,
    std::array<RenderGraph::ResourceId,3> inputs,std::array<RenderGraph::ResourceId,3> outputs,const std::string& name,
    std::optional<std::array<RenderGraph::ResourceId,2>> displayMask) const{
    const auto& source=sources_.at(slot);const auto& target=destinations_.at(destination);
    const std::array<RenderGraph::ResourceId,6> ids{inputs[0],inputs[1],inputs[2],outputs[0],outputs[1],outputs[2]};
    for(unsigned i=0;i<6;++i){if(ids[i]>=graph.resources().size())throw std::invalid_argument("Invalid multisample graph resource");
        for(unsigned j=0;j<i;++j)if(ids[i]==ids[j])throw std::invalid_argument("Aliased multisample graph resources");
        const auto expected=i<3?source.images[i]:target.images[i-3];
        VkImageAspectFlags aspect=i%3==1?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT;
        if(i%3==1&&source.depthStencil)aspect|=VK_IMAGE_ASPECT_STENCIL_BIT;
        if(graph.resources()[ids[i]].initial.image!=expected||graph.resources()[ids[i]].initial.aspectMask!=aspect)
            throw std::invalid_argument("Multisample graph resources must belong to this view");}
    for(auto input:inputs)if(std::none_of(graph.passes().begin(),graph.passes().end(),[&](const auto& pass){return std::find(pass.writes.begin(),pass.writes.end(),input)!=pass.writes.end();}))
        throw std::logic_error("Multisample resolve requires every scene attachment producer");
    if(hasDisplayMask()!=displayMask.has_value())throw std::invalid_argument("Multisample graph display attachments must match the view");
    if(displayMask){
        const auto sourceId=(*displayMask)[0],targetId=(*displayMask)[1];
        if(sourceId==targetId||sourceId>=graph.resources().size()||targetId>=graph.resources().size()
            ||std::find(ids.begin(),ids.end(),sourceId)!=ids.end()||std::find(ids.begin(),ids.end(),targetId)!=ids.end())
            throw std::invalid_argument("Invalid or aliased display-mask graph resources");
        if(graph.resources()[sourceId].initial.image!=source.images[3]||graph.resources()[targetId].initial.image!=target.images[3]
            ||graph.resources()[sourceId].initial.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT||graph.resources()[targetId].initial.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT)
            throw std::invalid_argument("Multisample display resources must belong to this view");
        if(std::none_of(graph.passes().begin(),graph.passes().end(),[&](const auto& pass){return std::find(pass.writes.begin(),pass.writes.end(),sourceId)!=pass.writes.end();}))
            throw std::logic_error("Multisample resolve requires a display-mask producer");
    }
    rhi::RenderPassBeginDesc begin;begin.renderPass=resolvePass_;begin.framebuffer=outputs_.at(destination);begin.extent=extent_;begin.clearValues.resize(attachmentCount_);begin.clearValues[1].depthStencil={1,0};
    if(hasDisplayMask())begin.clearValues[3].color.float32[0]=1;
    const auto pass=graph.addGraphicsPass(name,begin,[this,slot](rhi::ICommandRecorder& commands){
        recordResolveDraw(commands,slot);});
    for(auto input:inputs)graph.use(pass,input,RenderGraphUsage::Sampled,false);
    if(displayMask)graph.use(pass,(*displayMask)[0],RenderGraphUsage::Sampled,false);
    for(unsigned i=0;i<3;++i)graph.attachment(pass,outputs[i],i==1?RenderGraphUsage::DepthAttachment:RenderGraphUsage::ColorAttachment,
        i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if(displayMask)graph.attachment(pass,(*displayMask)[1],RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
RenderGraph::ResourceId SceneMultisampling::importDisplayMaskSource(RenderGraph& graph,std::uint32_t slot,const std::string& name) const {
    if(!hasDisplayMask())throw std::logic_error("This multisample view has no display-mask attachment");
    rhi::ImageBarrierDesc initial;initial.image=sources_.at(slot).images[3];initial.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    return graph.importImage(name+"-display-mask",initial);
}
}
