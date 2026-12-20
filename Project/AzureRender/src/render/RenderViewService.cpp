#include "render/SceneRenderExtent.hpp"
#include "RenderViewService.hpp"
#include "RenderViewOutput.hpp"
#include "TemporalReconstruction.hpp"
#include "SceneMultisampling.hpp"
#include "DepthBarrierAspects.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <atomic>
namespace azurerender {
namespace {
std::atomic<std::uint64_t> viewGeneration{1};
void validateExtent(VkExtent2D extent){
    if(!extent.width || !extent.height || extent.width>4096 || extent.height>4096)
        throw std::invalid_argument("Render view extent must be within 1..4096");
}
void validateCamera(const std::array<float,3>& position,const std::array<float,3>& target){
    float length=0;
    for(std::size_t i=0;i<3;++i){
        if(!std::isfinite(position[i]) || !std::isfinite(target[i]))throw std::invalid_argument("Render view camera must be finite");
        const float delta=position[i]-target[i];length+=delta*delta;
    }
    if(length<1e-8F || !std::isfinite(length))throw std::invalid_argument("Render view camera requires a direction");
}
struct View {
    RenderViewDescriptor descriptor;
    RenderContext context;
    SceneFrameData frame;
    std::unique_ptr<ISceneRenderer> renderer;
    std::unique_ptr<RenderViewOutput> output;
    std::unique_ptr<TemporalReconstruction> temporal;
    std::string temporalFallback,multisampleFallback;
    std::unique_ptr<SceneMultisampling> multisampling;
    std::array<rhi::GpuImage,5> images{};
    std::array<VkImageView,5> views{};
    VkImageView depthStencilView=VK_NULL_HANDLE;
    VkRenderPass scenePass=VK_NULL_HANDLE,shadowPass=VK_NULL_HANDLE;
    VkFramebuffer framebuffer=VK_NULL_HANDLE,shadowFramebuffer=VK_NULL_HANDLE;
    VkSampler sampler=VK_NULL_HANDLE;
    std::uint64_t lastUse=0,renderCount=0;
    std::uint64_t lastRenderSubmission=0,submittedRenderCount=0;
    std::uint64_t outputSubmission=0;
    RenderGraph::ResourceId outputResource=UINT32_MAX;
    bool requested=false,loaded=false;
    VkExtent2D pendingExtent{};
    ~View(){
        if(!context.rhi)return;
        if(renderer){try{renderer->onUnload(context);}catch(...){}}
        output.reset();
        temporal.reset();multisampling.reset();
        auto& rhi=*context.rhi;
        if(framebuffer)rhi.destroyFramebuffer(framebuffer);
        if(shadowFramebuffer)rhi.destroyFramebuffer(shadowFramebuffer);
        if(sampler)rhi.destroySampler(sampler);
        if(scenePass)rhi.destroyRenderPass(scenePass);
        if(shadowPass)rhi.destroyRenderPass(shadowPass);
        if(depthStencilView)rhi.destroyImageView(depthStencilView);
        for(const auto view:views)if(view)rhi.destroyImageView(view);
        for(auto& image:images)if(image.image)context.allocator->destroyImage(image);
    }
};
}
struct RenderViewService::State {
    struct Pending {std::shared_ptr<View> view;std::shared_ptr<bool> recorded;std::uint64_t previousUse,previousCount;};
    struct Slot{std::uint32_t generation=1;std::shared_ptr<View> view;};
    RenderContext base;
    Factory factory;
    PipelineFactory pipelineFactory;
    std::function<void()> waitIdle;
    std::vector<Slot> slots;
    std::vector<std::shared_ptr<View>> retired;
    std::vector<Pending> pending;
    std::uint64_t lastSubmitted=0,lastCanceled=0;
    std::uint64_t completed=0,lastScheduled=0;
    std::thread::id owner=std::this_thread::get_id();
    void check() const{if(owner!=std::this_thread::get_id())throw std::logic_error("Render views require their owner thread");}
    Slot& slot(RenderViewHandle handle){
        check();const auto index=static_cast<std::uint32_t>(handle);
        if(index>=slots.size() || slots[index].generation!=(handle>>32) || !slots[index].view)
            throw std::invalid_argument("Expired render view handle");
        return slots[index];
    }
    std::shared_ptr<View> make(const RenderViewDescriptor& descriptor,bool deferLoad=false){
        validateExtent(descriptor.extent);validateCamera(descriptor.cameraPosition,descriptor.cameraTarget);
        validateRenderSettings(descriptor.settings);
        auto view=std::make_shared<View>();view->descriptor=descriptor;view->context=base;
        auto& context=view->context;context.scene=descriptor.scene;context.renderSettings=&view->descriptor.settings;context.motionOutput=nullptr;context.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        context.snapshotAttachments.reset();
        context.sceneWorldCoordinates=descriptor.sceneWorldCoordinates;
        context.displayMaskEnabled=true;
        context.gpuTimingEnabled=false;context.timestampQueryPool=VK_NULL_HANDLE;context.submissionCounters=nullptr;
        const auto imageLimit = context.descriptorLimits.maxImageDimension2D;
        const auto physical = resolveSceneRenderExtent(descriptor.extent.width, descriptor.extent.height,
                                                       descriptor.settings, imageLimit);
        context.swapchainExtent = descriptor.extent;
        context.renderExtent = {physical.width, physical.height};
        if (imageLimit && context.shadowMapSize > imageLimit)
            throw std::invalid_argument("Render view shadow extent exceeds the device image limit");
        context.qaInstanceCount=1;context.preparedMeshes=nullptr;
        auto& rhi=*context.rhi;
        const auto shadowExtent=std::max(1u,context.shadowMapSize);
        const std::array<VkFormat,5> formats{context.sceneColorFormat,context.depthFormat,context.normalFormat,context.shadowFormat,VK_FORMAT_R8_UNORM};
        for(std::size_t i=0;i<5;++i){
            const bool depth=i==1 || i==3;const auto width=i==3?shadowExtent:context.renderExtent.width;
            const auto height=i==3?shadowExtent:context.renderExtent.height;
            view->images[i]=context.allocator->createImage2D(width,height,formats[i],
                (depth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                |(i==2 ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0));
            view->views[i]=rhi.createImageView(view->images[i].image,formats[i],depth?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT,1);
        }
        rhi::RenderPassDesc pass;
        pass.attachments={{formats[0],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false},
            {formats[1],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true,true,true},
            {formats[2],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false},
            {formats[4],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false}};
        pass.depthAttachment=1;pass.externalReadDependency=true;
        const auto& parent=base.scenePassDescription;
        const bool stencil=parent && parent->depthAttachment>=0 &&
            parent->attachments.at(parent->depthAttachment).clearStencil;
        pass.attachments[1].clearStencil=stencil;
        view->scenePass=rhi.createRenderPass(pass);
        // The framebuffer uses both aspects. Depth sampling keeps its single-aspect view.
        const auto depthAspects=depthBarrierAspects(formats[1]);
        if(depthAspects & VK_IMAGE_ASPECT_STENCIL_BIT)
            view->depthStencilView=rhi.createImageView(view->images[1].image,formats[1],depthAspects,1);
        context.scenePassDescription=std::make_shared<const rhi::RenderPassDesc>(pass);
        context.sceneDepthImage=view->images[1].image;context.sceneDepthView=view->views[1];
        context.sceneColorImages={view->images[0].image,view->images[2].image,view->images[4].image};
        rhi::RenderPassDesc shadow;shadow.attachments={{formats[3],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true,true,true}};
        shadow.depthAttachment=0;shadow.externalReadDependency=true;view->shadowPass=rhi.createRenderPass(shadow);
        const auto depthAttachment=view->depthStencilView ? view->depthStencilView : view->views[1];
        context.sceneDepthAttachmentView=depthAttachment;
        context.sceneColorViews={view->views[0],view->views[2],view->views[4]};
        view->framebuffer=rhi.createFramebuffer({view->scenePass,{view->views[0],depthAttachment,view->views[2],view->views[4]},context.renderExtent.width,context.renderExtent.height});
        view->shadowFramebuffer=rhi.createFramebuffer({view->shadowPass,{view->views[3]},shadowExtent,shadowExtent});
        view->sampler=rhi.createSampler({VK_FILTER_LINEAR,VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,0,false});
        context.sceneRenderPass=view->scenePass;context.sceneFramebuffer=view->framebuffer;
        context.shadowRenderPass=view->shadowPass;context.shadowFramebuffer=view->shadowFramebuffer;
        context.shadowImage=view->images[3].image;
        context.shadowImageView=view->views[3];context.shadowSampler=view->sampler;
        if (descriptor.featureIds) {
            if (!pipelineFactory) throw std::invalid_argument("Render view has no executable pipeline factory");
            view->renderer = pipelineFactory(descriptor.rendererId, *descriptor.featureIds);
        } else {
            view->renderer = factory(descriptor.rendererId);
        }
        if(!view->renderer)throw std::invalid_argument("Render view factory returned no renderer");
        validateSceneRendererCapabilities(view->renderer->capabilities());
        if(descriptor.settings.antiAliasing==3){
            if(view->renderer->capabilities().supportsMotionVectors){
                try{view->temporal=std::make_unique<TemporalReconstruction>(rhi,*context.allocator,context.renderExtent,context.depthFormat,
                    std::vector<TemporalSceneSource>{{view->images[0].image,view->views[0],view->images[1].image,view->views[1],view->images[4].image,view->views[4]}},context.shaderDirectory);
                    context.motionOutput=&view->temporal->motion();}
                catch(const std::exception& error){view->temporalFallback=error.what();}
            }else view->temporalFallback="Renderer does not provide motion vectors";
        }
        if(descriptor.settings.antiAliasing==4){
            try{
                if(stencil && !descriptor.multisampleStencil)throw std::runtime_error("Material stencil requires the single-sample scene target");
                if(descriptor.msaaSamples!=2 && descriptor.msaaSamples!=4)
                    throw std::runtime_error("Scene multisampling requires two or four samples");
                if(context.sceneColorFormat!=VK_FORMAT_R16G16B16A16_SFLOAT)
                    throw std::runtime_error("Multisample resolve requires an RGBA16F scene color target");
                const auto samples=descriptor.msaaSamples==2?VK_SAMPLE_COUNT_2_BIT:VK_SAMPLE_COUNT_4_BIT;
                if(!view->renderer->capabilities().supportsMultisampleShading)throw std::runtime_error("Renderer does not provide multisample shading");
                if(!rhi.supportsSampleShading()||!context.descriptorLimits.standardSampleLocations)throw std::runtime_error("Device lacks enabled standard sample shading");
                view->multisampling=std::make_unique<SceneMultisampling>(rhi,*context.allocator,context.renderExtent,context.depthFormat,context.normalFormat,
                    SceneSecondaryResolve::Average,context.maxFramesInFlight,std::vector<SceneMultisampleDestination>{{
                        {view->images[0].image,view->images[1].image,view->images[2].image,view->images[4].image},
                        {view->views[0],depthAttachment,view->views[2],view->views[4]}}},context.shaderDirectory,false,samples);
                context.rasterizationSamples=view->multisampling->samples();
                if (descriptor.reuseMsaaAttachments)
                    context.snapshotAttachments = view->multisampling->snapshotAttachments();
                context.sceneRenderPass=view->multisampling->renderPass();
                context.scenePassDescription=stencil ? view->multisampling->sourceDescription() : nullptr;
                // Single-sample destinations belong to the resolve, never to the source pass.
                context.sceneDepthImage=VK_NULL_HANDLE;context.sceneDepthView=VK_NULL_HANDLE;
                context.sceneDepthAttachmentView=VK_NULL_HANDLE;
                context.sceneColorImages={};context.sceneColorViews={};
                context.sceneFramebuffer=view->multisampling->framebuffer(0);
            }catch(const std::exception& error){view->multisampleFallback=error.what();}
        }
        const std::array<VkImageView,2> displayHistory=view->temporal
            ?std::array<VkImageView,2>{view->temporal->displayMaskView(0),view->temporal->displayMaskView(1)}:std::array<VkImageView,2>{};
        view->output=std::make_unique<RenderViewOutput>(context,view->views[0],view->sampler,descriptor.transfer,view->views[4],displayHistory);
        if(!deferLoad){view->renderer->onLoad(context);view->loaded=true;}
        return view;
    }
};
RenderViewService::RenderViewService(RenderContext base,Factory factory,std::function<void()> waitIdle,std::size_t capacity, PipelineFactory pipelineFactory)
    :state_(std::make_unique<State>()){
    if(!base.rhi || !base.allocator || !factory || !waitIdle || capacity==0 || capacity>3)
        throw std::invalid_argument("Render view service requires allocation, lifecycle and 1..3 slots");
    state_->base=std::move(base);state_->factory=std::move(factory);state_->waitIdle=std::move(waitIdle);state_->slots.resize(capacity);
    state_->pipelineFactory = std::move(pipelineFactory);
    state_->pending.reserve(capacity);
}
void RenderViewService::setScheduledCommandBuffer(VkCommandBuffer command) {
    for (auto& pending : state_->pending) pending.view->context.commandBuffer = command;
}

RenderViewService::~RenderViewService(){
    if(state_){try{state_->waitIdle();state_->retired.clear();for(auto& slot:state_->slots)slot.view.reset();}catch(...){std::terminate();}}
}
RenderViewHandle RenderViewService::create(const RenderViewDescriptor& descriptor){
    return createView(descriptor,false);
}
RenderViewHandle RenderViewService::createDeferred(const RenderViewDescriptor& descriptor){
    return createView(descriptor,true);
}
RenderViewHandle RenderViewService::createView(const RenderViewDescriptor& descriptor,bool deferLoad){
    state_->check();
    const auto active=std::count_if(state_->slots.begin(),state_->slots.end(),[](const auto& slot){return static_cast<bool>(slot.view);});
    if(static_cast<std::size_t>(active)+state_->retired.size()>=state_->slots.size())throw std::runtime_error("Render view budget awaits GPU retirement");
    for(std::size_t i=0;i<state_->slots.size();++i){auto& slot=state_->slots[i];if(!slot.view){
        const auto generation=viewGeneration.fetch_add(1);
        if(generation>std::numeric_limits<std::uint32_t>::max())throw std::overflow_error("Render view generation exhausted");
        slot.generation=static_cast<std::uint32_t>(generation);
        slot.view=state_->make(descriptor,deferLoad);return (static_cast<std::uint64_t>(slot.generation)<<32)|i;
    }}throw std::runtime_error("Render view capacity exhausted");
}
bool RenderViewService::prepare(RenderViewHandle handle,decltype(RenderContext::preparedMeshes) meshes,double budgetMs,
                                bool backgroundPipelines,SceneViewPreparation* preparation){
    auto& view=*state_->slot(handle).view;
    if(view.loaded)return true;
    auto context=view.context;
    context.preparedMeshes=meshes;
    context.sceneViewPreparation=preparation;
    context.backgroundPipelinePreparation |= backgroundPipelines;
    return view.loaded=view.renderer->prepareLoad(context,budgetMs);
}
void RenderViewService::request(RenderViewHandle handle){state_->slot(handle).view->requested=true;}
void RenderViewService::resize(RenderViewHandle handle,VkExtent2D extent){
    validateExtent(extent);auto& view=*state_->slot(handle).view;
    if(view.descriptor.extent.width==extent.width && view.descriptor.extent.height==extent.height)return;
    view.pendingExtent=extent;view.requested=true;
}
void RenderViewService::setCamera(RenderViewHandle handle,const std::array<float,3>& position,const std::array<float,3>& target){
    validateCamera(position,target);auto& view=*state_->slot(handle).view;
    view.descriptor.cameraPosition=position;view.descriptor.cameraTarget=target;view.requested=true;
}
void RenderViewService::setCamera(RenderViewHandle handle,const CameraViewDescriptor& camera){
    setCamera(handle,camera.position,camera.target);
    auto& settings=state_->slot(handle).view->descriptor.settings;
    settings.cameraView=camera;
    settings.cameraNear=camera.nearPlane;
    settings.cameraFar=camera.farPlane;
}
void RenderViewService::schedule(RenderGraph& graph,const SceneFrameData& frame,const RenderContext& recording,std::uint64_t submission){
    state_->check();
    if(!state_->pending.empty())throw std::logic_error("Render views await submission or cancellation");
    if(submission==0 || submission<=state_->completed || submission<=state_->lastScheduled)
        throw std::invalid_argument("Render view scheduling requires an increasing pending submission");
    state_->lastScheduled=submission;
    for(std::size_t index=0;index<state_->slots.size();++index){
        auto& slot=state_->slots[index];auto view=slot.view;if(!view || !view->loaded || !view->requested)continue;
        if(view->pendingExtent.width){
            if(view->lastUse>state_->completed)continue;
            auto descriptor=view->descriptor;descriptor.extent=view->pendingExtent;
            auto replacement=state_->make(descriptor);replacement->requested=true;replacement->renderCount=view->renderCount;
            slot.view=replacement;view=std::move(replacement);
        }
        // Recording contexts are view-owned: reference-capturing renderer callbacks remain valid.
        view->context.commandBuffer=recording.commandBuffer;view->context.commands=recording.commands;
        view->context.currentFrame=recording.currentFrame;view->context.imageIndex=0;
        if(view->multisampling)view->context.sceneFramebuffer=view->multisampling->framebuffer(recording.currentFrame);
        view->frame=frame;view->frame.renderSettings=&view->descriptor.settings;
        view->frame.currentFrame=recording.currentFrame;
        view->frame.cameraOverride=true;
        view->frame.camera={};
        view->frame.camera.source=RenderCameraSource::SceneView;
        view->frame.camera.view.position=view->descriptor.cameraPosition;
        view->frame.camera.view.target=view->descriptor.cameraTarget;
        view->frame.camera.view.nearPlane=view->descriptor.settings.cameraNear;
        view->frame.camera.view.farPlane=view->descriptor.settings.cameraFar;
        if(auto& authored=view->descriptor.settings.cameraView;authored){
            authored->position=view->descriptor.cameraPosition;authored->target=view->descriptor.cameraTarget;
            view->frame.camera.view=*authored;
        }
        view->frame.sceneSnapshot=view->descriptor.useFrameScene && frame.sceneSnapshot
            ? frame.sceneSnapshot : std::make_shared<const scene::SceneDescription>(view->descriptor.scene);
        std::copy(view->descriptor.cameraPosition.begin(),view->descriptor.cameraPosition.end(),view->frame.cameraPosition);
        std::copy(view->descriptor.cameraTarget.begin(),view->descriptor.cameraTarget.end(),view->frame.cameraTarget);
        view->frame.swapchainWidth=view->context.renderExtent.width;view->frame.swapchainHeight=view->context.renderExtent.height;
        view->frame.projectionExtent = view->descriptor.extent;
        view->renderer->updateFrame(view->frame);
        auto import=[&](std::size_t i){rhi::ImageBarrierDesc initial{};initial.image=view->images[i].image;
            initial.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
            if(i==1)initial.aspectMask=depthBarrierAspects(view->context.depthFormat);
            if(i==3)initial.aspectMask=depthBarrierAspects(view->context.shadowFormat);
            return graph.importImage("view-"+std::to_string(index)+"-"+std::to_string(i),initial,view->views[i]);};
        SceneGraphResources resources{import(0),import(1),import(2),import(3)};
        resources.displayMask=import(4);
        bool temporalReady=false;std::array<RenderGraph::ResourceId,2> motion{};
        if(view->temporal){motion=view->temporal->importMotion(graph,"view-"+std::to_string(index));resources.motion=motion[0];resources.motionSurfaceDepth=motion[1];
            const auto* rendererState=view->renderer->sceneState();
            if(rendererState&&rendererState->temporalFrame){view->temporal->prepare(*rendererState->temporalFrame,recording.currentFrame,0);temporalReady=true;}
            else view->temporal->cancel();}
        const auto firstPass=graph.passes().size();
        auto sceneResources=resources;std::array<RenderGraph::ResourceId,3> samples{};
        if(view->multisampling){samples=view->multisampling->importSources(graph,recording.currentFrame,"view-samples-"+std::to_string(index));
            sceneResources.color=samples[0];sceneResources.depth=samples[1];sceneResources.normal=samples[2];
            sceneResources.displayMask=view->multisampling->importDisplayMaskSource(graph,recording.currentFrame,"view-samples-"+std::to_string(index));}
        view->renderer->registerPasses(graph,sceneResources,view->context);
        if(view->multisampling)view->multisampling->schedule(graph,recording.currentFrame,0,samples,{resources.color,resources.depth,resources.normal},"view-multisample-"+std::to_string(index),
            std::array<RenderGraph::ResourceId,2>{sceneResources.displayMask,resources.displayMask});
        auto displayMaskForGrade=resources.displayMask;unsigned displayHistorySelector=0;
        if(temporalReady){const auto resolved=view->temporal->schedule(graph,resources.color,resources.depth,motion,"view-"+std::to_string(index),resources.displayMask);
            if(resolved){displayMaskForGrade=*resolved;displayHistorySelector=1+view->temporal->preparedDisplayMaskIndex();}}
        view->outputResource=view->output->schedule(graph,resources.color,"view-"+std::to_string(index),
            temporalReady,displayMaskForGrade,displayHistorySelector);
        view->outputSubmission=submission;
        // The one-shot graph retains the owner through recording and worker joins.
        const auto lease=std::make_shared<std::shared_ptr<View>>(view);
        const auto recorded=std::make_shared<bool>(false);
        const auto owner=graph.addPass("view-owner-"+std::to_string(index),[lease,recorded]{*recorded=true;lease->reset();});
        for(auto pass=firstPass;pass<owner;++pass)graph.dependsOn(owner,static_cast<RenderGraph::PassId>(pass));
        state_->pending.push_back({view,recorded,view->lastUse,view->renderCount});
        view->lastUse=std::max(view->lastUse,submission);view->requested=false;++view->renderCount;
    }
}
bool RenderViewService::submitted(std::uint64_t submission) noexcept {
    if(state_->owner!=std::this_thread::get_id()||!submission||submission!=state_->lastScheduled
        ||submission<=state_->lastSubmitted||submission<=state_->lastCanceled)return false;
    for(const auto& pending:state_->pending)if(!*pending.recorded)return false;
    for(const auto& pending:state_->pending) {
        pending.view->renderer->onFrameSubmitted(submission);
        if(pending.view->temporal)pending.view->temporal->commit(submission);
        pending.view->lastRenderSubmission=submission;++pending.view->submittedRenderCount;
    }
    state_->pending.clear();state_->lastSubmitted=submission;return true;
}
bool RenderViewService::cancel(std::uint64_t submission) noexcept {
    if(state_->owner!=std::this_thread::get_id()||!submission||submission!=state_->lastScheduled
        ||submission<=state_->lastSubmitted||submission<=state_->lastCanceled)return false;
    for(const auto& pending:state_->pending) {
        auto& view=*pending.view;view.renderer->onFrameAbandoned();view.requested=true;
        if(view.temporal)view.temporal->cancel();
        if(view.lastUse==submission)view.lastUse=pending.previousUse;
        view.renderCount=pending.previousCount;
    }
    state_->pending.clear();state_->lastCanceled=submission;return true;
}
void RenderViewService::complete(std::uint64_t submission){
    state_->check();state_->completed=std::max(state_->completed,submission);
    auto& retired=state_->retired;retired.erase(std::remove_if(retired.begin(),retired.end(),[&](const auto& view){return view->lastUse<=state_->completed;}),retired.end());
}
VkImageView RenderViewService::sample(RenderViewHandle handle,std::uint64_t submission){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount || submission==0 || submission<=state_->completed)throw std::invalid_argument("Render view sampling requires a rendered output and pending submission");
    if(view.pendingExtent.width)return VK_NULL_HANDLE;
    view.lastUse=std::max(view.lastUse,submission);return view.output->view();
}
std::optional<RenderViewSample> RenderViewService::sampleForGraph(
        RenderViewHandle handle,RenderGraph& graph,std::uint64_t submission){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount)return std::nullopt;
    const auto sampled=sample(handle,submission);
    if(!sampled)return std::nullopt;
    const auto image=view.output->image().image;
    if(view.outputSubmission==submission){
        if(graph.resources().at(view.outputResource).initial.image!=image)
            throw std::invalid_argument("Render view output belongs to a different graph");
        return RenderViewSample{sampled,view.outputResource};
    }
    rhi::ImageBarrierDesc initial{};
    initial.image=image;initial.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    initial.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    initial.dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    initial.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    return RenderViewSample{sampled,graph.importImage("view-cached-"+std::to_string(handle),initial)};
}
void RenderViewService::release(RenderViewHandle handle){
    auto& slot=state_->slot(handle);if(slot.generation==std::numeric_limits<std::uint32_t>::max())throw std::overflow_error("Render view generation exhausted");
    if(slot.view->lastUse>state_->completed)state_->retired.push_back(slot.view);
    slot.view.reset();++slot.generation;
}
nlohmann::json RenderViewService::describe(RenderViewHandle handle) const{
    const auto& view=*state_->slot(handle).view;return {{"schemaVersion",1},
        {"features",view.descriptor.featureIds ? nlohmann::json(*view.descriptor.featureIds) : nlohmann::json(nullptr)},{"extent",{view.descriptor.extent.width,view.descriptor.extent.height}},
        {"sceneExtent",{view.context.renderExtent.width,view.context.renderExtent.height}},{"antiAliasing",view.descriptor.settings.antiAliasing},
        {"frameExtent",{view.frame.swapchainWidth,view.frame.swapchainHeight}},
        {"projectionExtent",{view.frame.projectionExtent.width,view.frame.projectionExtent.height}},
        {"renderCameraPosition",view.frame.camera.view.position},{"renderCameraTarget",view.frame.camera.view.target},{"cameraPosition",view.descriptor.cameraPosition},{"cameraTarget",view.descriptor.cameraTarget},
        {"renderCount",view.renderCount},{"colorImage",reinterpret_cast<std::uintptr_t>(view.images[0].image)},
        {"lastRenderSubmission",view.lastRenderSubmission},{"submittedRenderCount",view.submittedRenderCount},
        {"sceneAttachmentFormats",{view.context.sceneColorFormat,view.context.depthFormat,view.context.normalFormat}},
        {"displayMaskFormat",VK_FORMAT_R8_UNORM},{"displayMaskBytes",std::uint64_t(view.context.renderExtent.width)*view.context.renderExtent.height},
        {"temporalDisplayMaskFormat",TemporalReconstruction::kDisplayMaskHistoryFormat},{"temporalDisplayMaskBytes",view.temporal?view.temporal->displayMaskByteSize():0},
        {"requestedRasterizationSamples",view.descriptor.settings.antiAliasing==4?view.descriptor.msaaSamples:1u},
        {"multisampleStencil",view.descriptor.multisampleStencil},
        {"multisampleSpatialMode",view.descriptor.settings.antiAliasing==4?nlohmann::json(view.output->spatialMode(false)):nlohmann::json(nullptr)},
        {"rasterizationSamples",static_cast<unsigned>(view.context.rasterizationSamples)},{"multisampleSourceSlots",view.multisampling?view.context.maxFramesInFlight:0},
        {"multisampleBytes",view.multisampling?view.multisampling->byteSize():0},{"multisampleAllocatedBytes",view.multisampling?view.multisampling->allocatedByteSize():0},
        {"multisampleFallback",view.multisampleFallback},{"temporalAvailable",view.temporal!=nullptr},{"temporalHistorySubmission",view.temporal?view.temporal->historySubmission():0},
        {"temporalBytes",view.temporal?view.temporal->byteSize():0},{"temporalFallback",view.temporalFallback},
        {"resolvedImage",reinterpret_cast<std::uintptr_t>(view.output->image().image)},
        {"outputFormat",view.descriptor.transfer==ViewColorTransfer::Linear?"rgba8-linear":"rgba8-srgb-encoded"},
        {"lastUseSubmission",view.lastUse},{"completedSubmission",state_->completed},{"requested",view.requested},
        {"renderer",view.descriptor.rendererId},{"worldCoordinates",view.descriptor.sceneWorldCoordinates},
        {"capacity",state_->slots.size()},{"retired",state_->retired.size()}};
}
void RenderViewService::clear(){
    state_->check();for(std::size_t i=0;i<state_->slots.size();++i)if(state_->slots[i].view)
        release((static_cast<std::uint64_t>(state_->slots[i].generation)<<32)|i);
}
std::vector<unsigned char> RenderViewService::readPixels(RenderViewHandle handle){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount || view.lastUse>state_->completed)throw std::logic_error("View readback requires GPU completion");
    const auto& image=view.output->image();const auto bytes=static_cast<VkDeviceSize>(image.width)*image.height*4;
    auto buffer=view.context.allocator->createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
    try{
        view.context.rhi->executeOneShot([&](rhi::ICommandRecorder& commands){
            rhi::ImageBarrierDesc barrier{};barrier.image=image.image;
            barrier.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;barrier.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;
            barrier.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            commands.imageBarrier(barrier);commands.copyImageToBuffer(image.image,buffer.buffer,{image.width,image.height});
            barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;barrier.dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;commands.imageBarrier(barrier);
        });
        view.context.allocator->invalidate(buffer,0,bytes);
        std::vector<unsigned char> pixels(static_cast<std::size_t>(bytes));std::memcpy(pixels.data(),buffer.mapped,pixels.size());
        view.context.allocator->destroyBuffer(buffer);return pixels;
    }catch(...){view.context.allocator->destroyBuffer(buffer);throw;}
}
}
