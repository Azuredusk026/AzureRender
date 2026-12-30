#include "render/RenderViewService.hpp"
#include "render/OffscreenSurface.hpp"
#include "render/ViewRenderer.hpp"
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
    ViewRenderer pipeline;
    RenderContext context;
    SceneFrameData frame;
    std::unique_ptr<ISceneRenderer> renderer;
    OffscreenSurface surface;
    std::uint64_t lastUse=0,renderCount=0;
    std::uint64_t lastRenderSubmission=0,submittedRenderCount=0;
    std::uint64_t outputSubmission=0, sampledSubmission=0, beforeSample=0;
    RenderGraph::ResourceId outputResource=UINT32_MAX;
    bool requested=false,loaded=false;
    VkExtent2D pendingExtent{};
    // The view owns the context and camera snapshot borrowed by graph callbacks.
    ViewFrameInput stage(const SceneFrameData& source, const RenderContext& recording, std::size_t index) {
        context.commandBuffer = recording.commandBuffer;
        context.commands = recording.commands;
        context.currentFrame = recording.currentFrame;
        context.imageIndex = 0;
        frame = source;
        frame.renderSettings = &descriptor.settings;
        frame.currentFrame = recording.currentFrame;
        frame.cameraOverride = true;
        frame.camera = {};
        frame.camera.source = RenderCameraSource::SceneView;
        auto& camera = frame.camera.view;
        camera.position = descriptor.cameraPosition;
        camera.target = descriptor.cameraTarget;
        camera.nearPlane = descriptor.settings.cameraNear;
        camera.farPlane = descriptor.settings.cameraFar;
        if (auto& authored = descriptor.settings.cameraView) {
            authored->position = camera.position;
            authored->target = camera.target;
            camera = *authored;
        }
        frame.sceneSnapshot = descriptor.useFrameScene && source.sceneSnapshot
            ? source.sceneSnapshot : std::make_shared<const scene::SceneDescription>(descriptor.scene);
        std::copy(camera.position.begin(), camera.position.end(), frame.cameraPosition);
        std::copy(camera.target.begin(), camera.target.end(), frame.cameraTarget);
        frame.swapchainWidth = context.renderExtent.width;
        frame.swapchainHeight = context.renderExtent.height;
        frame.projectionExtent = descriptor.extent;
        return {frame, context, *surface.targets, renderer.get(), surface.sampling.multisample(),
                surface.sampling.temporal(), index, std::nullopt, nullptr, surface.output.get()};
    }
    ~View() {
        if (renderer) {
            try { renderer->onUnload(context); } catch (...) {}
        }
    }
};
}
struct RenderViewService::State {
    struct Pending {
        std::shared_ptr<View> view;
        std::shared_ptr<bool> recorded;
        std::uint64_t previousUse, previousCount;
        ViewFrameInput input; // Borrows only the view held above.
    };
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
        view->pipeline.configure(descriptor.profile.value_or(RendererProfile::select(descriptor.rendererId)));
        auto& context = view->context;
        context.rendererProfile = &view->pipeline.profile();
        context.scene = descriptor.scene;
        context.renderSettings = &view->descriptor.settings;
        context.sceneWorldCoordinates = descriptor.sceneWorldCoordinates;
        context.displayMaskEnabled = true;
        context.gpuTimingEnabled = false;
        context.timestampQueryPool = VK_NULL_HANDLE;
        context.submissionCounters = nullptr;
        context.currentFrame = context.imageIndex = 0;
        context.qaInstanceCount = 1;
        context.preparedMeshes = nullptr;
        if (descriptor.featureIds) {
            if (!pipelineFactory) throw std::invalid_argument("Render view has no executable pipeline factory");
            view->renderer = pipelineFactory(descriptor.rendererId, *descriptor.featureIds);
        } else {
            view->renderer = factory(descriptor.rendererId);
        }
        if(!view->renderer)throw std::invalid_argument("Render view factory returned no renderer");
        const auto capabilities = view->renderer->capabilities();
        validateSceneRendererCapabilities(capabilities);
        view->surface.open(context, view->descriptor, view->pipeline.profile(), capabilities);
        if(!deferLoad){view->renderer->onLoad(context);view->loaded=true;}
        return view;
    }

    void applyResize(Slot& slot) {
        const auto& view = slot.view;
        if (!view || !view->loaded || !view->pendingExtent.width || view->lastUse > completed) return;
        auto descriptor = view->descriptor;
        descriptor.extent = view->pendingExtent;
        auto replacement = make(descriptor);
        replacement->requested = true;
        replacement->renderCount = view->renderCount;
        replacement->submittedRenderCount = view->submittedRenderCount;
        slot.view = std::move(replacement);
    }

    bool inFlight() const noexcept {
        const auto busy = [this](const auto& view) { return view && view->lastUse > completed; };
        for (const auto& slot : slots) if (busy(slot.view)) return true;
        return std::any_of(retired.begin(), retired.end(), busy);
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

RenderViewService::~RenderViewService() {
    if (!state_ || !state_->inFlight()) return;
    try { state_->waitIdle(); }
    catch (...) { std::terminate(); }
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
    if (!view.renderer->prepareLoad(context, budgetMs)) return false;
    view.loaded = true;
    state_->applyResize(state_->slot(handle));
    return true;
}
void RenderViewService::request(RenderViewHandle handle){state_->slot(handle).view->requested=true;}
void RenderViewService::resize(RenderViewHandle handle,VkExtent2D extent){
    validateExtent(extent);
    auto& slot = state_->slot(handle);
    auto& view = *slot.view;
    if (view.descriptor.extent.width == extent.width && view.descriptor.extent.height == extent.height) {
        view.pendingExtent = {};
        return;
    }
    view.pendingExtent = extent;
    view.requested = true;
    state_->applyResize(slot);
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
    state_->lastScheduled = submission;
    try {
        for (std::size_t index = 0; index < state_->slots.size(); ++index) {
            auto view = state_->slots[index].view;
            if (!view || !view->loaded || !view->requested || view->pendingExtent.width) continue;

            // Register ownership before the first callback that can prepare history.
            auto input = view->stage(frame, recording, index);
            const auto recorded = std::make_shared<bool>(false);
            state_->pending.push_back({view, recorded, view->lastUse, view->renderCount, input});
            view->renderer->updateFrame(input.frame);
            const auto firstPass = graph.passes().size();
            const auto result = view->pipeline.renderFrame(input, graph);
            view->outputResource = result.output;
            view->outputSubmission = submission;

            // Keep resources alive until all recording callbacks and workers finish.
            const auto lease = std::make_shared<std::shared_ptr<View>>(view);
            const auto owner = graph.addPass("view-owner-" + std::to_string(index), [lease, recorded] {
                *recorded = true;
                lease->reset();
            });
            for (auto pass = firstPass; pass < owner; ++pass)
                graph.dependsOn(owner, static_cast<RenderGraph::PassId>(pass));
            view->lastUse = std::max(view->lastUse, submission);
            view->requested = false;
            ++view->renderCount;
        }
    } catch (...) {
        cancel(submission);
        throw;
    }
}
bool RenderViewService::submitted(std::uint64_t submission) noexcept {
    if(state_->owner!=std::this_thread::get_id()||!submission||submission!=state_->lastScheduled
        ||submission<=state_->lastSubmitted||submission<=state_->lastCanceled)return false;
    for(const auto& pending:state_->pending)if(!*pending.recorded)return false;
    for(const auto& pending:state_->pending) {
        pending.view->pipeline.submitted(pending.input, submission);
        pending.view->lastRenderSubmission=submission;++pending.view->submittedRenderCount;
    }
    state_->pending.clear();state_->lastSubmitted=submission;return true;
}
bool RenderViewService::cancel(std::uint64_t submission) noexcept {
    if(state_->owner!=std::this_thread::get_id()||!submission||submission!=state_->lastScheduled
        ||submission<=state_->lastSubmitted||submission<=state_->lastCanceled)return false;
    for(const auto& pending:state_->pending) {
        auto& view = *pending.view;
        view.pipeline.abandoned(pending.input);
        view.requested = true;
        if(view.lastUse==submission)view.lastUse=pending.previousUse;
        view.outputSubmission = view.lastRenderSubmission;
        view.renderCount=pending.previousCount;
    }
    // Static views have readers even in frames with no new camera draw.
    const auto restore = [submission](const auto& view) {
        if (view && view->sampledSubmission == submission && view->lastUse == submission)
            view->lastUse = view->beforeSample;
    };
    for (const auto& slot : state_->slots) restore(slot.view);
    for (const auto& view : state_->retired) restore(view);
    state_->pending.clear();state_->lastCanceled=submission;return true;
}
void RenderViewService::complete(std::uint64_t submission){
    state_->check();state_->completed=std::max(state_->completed,submission);
    for (auto& slot : state_->slots) state_->applyResize(slot);
    auto& retired=state_->retired;retired.erase(std::remove_if(retired.begin(),retired.end(),[&](const auto& view){return view->lastUse<=state_->completed;}),retired.end());
}
VkImageView RenderViewService::sample(RenderViewHandle handle,std::uint64_t submission){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount || submission==0 || submission<=state_->completed)throw std::invalid_argument("Render view sampling requires a rendered output and pending submission");
    if (view.pendingExtent.width || !view.outputSubmission) return VK_NULL_HANDLE;
    if (view.lastUse < submission) {
        view.sampledSubmission = submission;
        view.beforeSample = view.lastUse;
    }
    view.lastUse=std::max(view.lastUse,submission);return view.surface.sampleView();
}
std::optional<RenderViewSample> RenderViewService::sampleForGraph(
        RenderViewHandle handle,RenderGraph& graph,std::uint64_t submission){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount)return std::nullopt;
    const auto sampled=sample(handle,submission);
    if(!sampled)return std::nullopt;
    const auto image=view.surface.sampleImage();
    const auto layout = view.surface.output ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                    : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    if(view.outputSubmission==submission){
        if(graph.resources().at(view.outputResource).initial.image!=image)
            throw std::invalid_argument("Render view output belongs to a different graph");
        return RenderViewSample{sampled,view.outputResource,layout};
    }
    rhi::ImageBarrierDesc initial{};
    initial.image=image;
    initial.aspectMask=view.surface.output ? VK_IMAGE_ASPECT_COLOR_BIT : depthBarrierAspects(view.context.depthFormat);
    initial.newLayout=layout;
    initial.dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    initial.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    return RenderViewSample{sampled,graph.importImage("view-cached-"+std::to_string(handle),initial,sampled),layout};
}
void RenderViewService::release(RenderViewHandle handle){
    auto& slot=state_->slot(handle);if(slot.generation==std::numeric_limits<std::uint32_t>::max())throw std::overflow_error("Render view generation exhausted");
    if(slot.view->lastUse>state_->completed)state_->retired.push_back(slot.view);
    slot.view.reset();++slot.generation;
}
nlohmann::json RenderViewService::describe(RenderViewHandle handle) const{
    const auto& view = *state_->slot(handle).view;
    const auto* msaa = view.surface.sampling.multisample();
    const auto* temporal = view.surface.sampling.temporal();
    return {{"schemaVersion",1},
        {"features",view.descriptor.featureIds ? nlohmann::json(*view.descriptor.featureIds) : nlohmann::json(nullptr)},{"extent",{view.descriptor.extent.width,view.descriptor.extent.height}},
        {"sceneExtent",{view.context.renderExtent.width,view.context.renderExtent.height}},{"antiAliasing",view.descriptor.settings.antiAliasing},
        {"frameExtent",{view.frame.swapchainWidth,view.frame.swapchainHeight}},
        {"projectionExtent",{view.frame.projectionExtent.width,view.frame.projectionExtent.height}},
        {"renderCameraPosition",view.frame.camera.view.position},{"renderCameraTarget",view.frame.camera.view.target},{"cameraPosition",view.descriptor.cameraPosition},{"cameraTarget",view.descriptor.cameraTarget},
        {"renderCount",view.renderCount},{"colorImage",reinterpret_cast<std::uintptr_t>(view.surface.targets->at(0).color.image)},
        {"lastRenderSubmission",view.lastRenderSubmission},{"submittedRenderCount",view.submittedRenderCount},
        {"sceneAttachmentFormats",{view.context.sceneColorFormat,view.context.depthFormat,view.context.normalFormat}},
        {"displayMaskFormat",VK_FORMAT_R8_UNORM},{"displayMaskBytes",std::uint64_t(view.context.renderExtent.width)*view.context.renderExtent.height},
        {"temporalDisplayMaskFormat",TemporalReconstruction::kDisplayMaskHistoryFormat},{"temporalDisplayMaskBytes",temporal?temporal->displayMaskByteSize():0},
        {"requestedRasterizationSamples",view.descriptor.settings.antiAliasing==4?view.descriptor.msaaSamples:1u},
        {"multisampleStencil",view.descriptor.multisampleStencil},
        {"multisampleSpatialMode",view.surface.output && view.descriptor.settings.antiAliasing==4?nlohmann::json(view.surface.output->spatialMode(false)):nlohmann::json(nullptr)},
        {"rasterizationSamples",static_cast<unsigned>(view.context.rasterizationSamples)},{"multisampleSourceSlots",msaa?view.context.maxFramesInFlight:0},
        {"multisampleBytes",msaa?msaa->byteSize():0},{"multisampleAllocatedBytes",msaa?msaa->allocatedByteSize():0},
        {"multisampleFallback",view.surface.sampling.multisampleFallback()},{"temporalAvailable",temporal!=nullptr},{"temporalHistorySubmission",temporal?temporal->historySubmission():0},
        {"temporalBytes",temporal?temporal->byteSize():0},{"temporalFallback",view.surface.sampling.temporalFallback()},
        {"resolvedImage",reinterpret_cast<std::uintptr_t>(view.surface.sampleImage())},
        {"profile",view.pipeline.profile().id},{"viewFeatures",view.pipeline.profile().features},
        {"outputFormat",!view.surface.output ? "depth" : view.descriptor.transfer==ViewColorTransfer::Linear?"rgba8-linear":"rgba8-srgb-encoded"},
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
    if(!view.lastRenderSubmission || view.lastUse>state_->completed)throw std::logic_error("View readback requires GPU completion");
    if (!view.surface.output) throw std::logic_error("Depth views expose a sampled depth texture, not RGBA readback");
    const auto& image=view.surface.output->image();const auto bytes=static_cast<VkDeviceSize>(image.width)*image.height*4;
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
