#include "render/RenderViewService.hpp"
#include "render/OffscreenSubmission.hpp"
#include "render/OffscreenView.hpp"
#include "render/reload/RenderReloadService.hpp"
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
using View = detail::OffscreenView;
}
struct RenderViewService::State {
    // The graph may outlive cancellation. Its final pass releases the view
    // after all dependencies have recorded, independently of GPU retirement.
    struct GraphLease {
        std::shared_ptr<View> owner;
    };
    struct Pending {
        std::shared_ptr<View> view;
        std::shared_ptr<GraphLease> graph;
        std::uint64_t previousUse, previousCount;
        ViewFrameInput input;

        Pending(const std::shared_ptr<View>& target, const SceneFrameData& frame,
                const RenderContext& recording, std::size_t index)
            : view(target), graph(std::make_shared<GraphLease>(GraphLease{target})),
              previousUse(target->lastUse), previousCount(target->renderCount),
              input(target->stage(frame, recording, index)) {
            input.context.commandBuffer = recording.commandBuffer;
            input.context.commands = recording.commands;
        }
        Pending(Pending&&) noexcept = default;
        ~Pending() {
            if (!view) return;
            input.context.commands = nullptr;
            input.context.commandBuffer = VK_NULL_HANDLE;
            view->frame.sceneSnapshot.reset();
            view->frame.animations.clear();
        }
    };
    struct Slot {
        std::uint32_t generation = 1;
        std::shared_ptr<View> view;
        std::unique_ptr<RenderReloadService> reload;
    };
    RenderContext base;
    Factory factory;
    PipelineFactory pipelineFactory;
    std::function<void()> waitIdle;
    std::vector<Slot> slots;
    std::vector<std::shared_ptr<View>> retired;
    std::vector<Pending> pending;
    detail::OffscreenSubmission candidate;
    SubmissionRetirement retiredPrograms;
    std::uint64_t completed = 0;
    std::thread::id owner = std::this_thread::get_id();

    bool scheduled(std::uint64_t serial) const noexcept {
        return owner == std::this_thread::get_id() && candidate.ready(serial);
    }

    void collectRetired() noexcept {
        retired.erase(std::remove_if(retired.begin(), retired.end(),
                                     [this](const auto& view) { return view->lastUse <= completed; }),
                      retired.end());
    }
    void check() const{if(owner!=std::this_thread::get_id())throw std::logic_error("Render views require their owner thread");}
    Slot& slot(RenderViewHandle handle){
        check();const auto index=static_cast<std::uint32_t>(handle);
        if(index>=slots.size() || slots[index].generation!=(handle>>32) || !slots[index].view)
            throw std::invalid_argument("Expired render view handle");
        return slots[index];
    }
    std::shared_ptr<View> make(const RenderViewDescriptor& descriptor, bool deferLoad = false,
                               const std::string& shaders = {}, std::shared_ptr<const void> lease = {}) {
        validateExtent(descriptor.extent);
        auto view = std::make_shared<View>(descriptor, base);
        auto& context = view->context;
        if (!shaders.empty()) context.shaderDirectory = shaders;
        view->shaderLease = std::move(lease);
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
        auto replacement = make(view->resized(), false, view->context.shaderDirectory, view->shaderLease);
        replacement->requested = true;
        replacement->renderCount = view->renderCount;
        replacement->submittedRenderCount = view->submittedRenderCount;
        slot.view = std::move(replacement);
    }

    // Keep the caller's view handle stable. Framebuffers, descriptors and
    // material bindings retire together with the previous attachment set.
    struct Reload final : StagedRenderReload {
        State& owner;
        Slot& slot;
        const RenderReloadBatch& batch;
        std::shared_ptr<View> source, incoming;
        using Program = std::unique_ptr<RenderViewOutput::ResolveProgram>;
        std::future<Program> building;
        Program resolve;

        Reload(State& owner, Slot& slot, const RenderReloadBatch& batch)
            : owner(owner), slot(slot), batch(batch) {}
        bool prepare() override {
            if (owner.retired.size() >= owner.slots.size() || slot.view->pendingExtent.width) return false;
            if (batch.programs.size() == 1 && batch.programs.front() == "view_resolve.frag.spv" &&
                batch.materials.empty() && slot.view->surface.output) {
                if (!building.valid()) {
                    source = slot.view;
                    building = std::async(std::launch::async, [this] {
                        return source->surface.output->buildResolve(batch.directory);
                    });
                }
                if (building.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
                resolve = building.get();
                return true;
            }
            if (!incoming || slot.view != source) {
                source = slot.view;
                auto descriptor = slot.view->resized();
                for (auto& resource : descriptor.scene.resources) {
                    for (auto& entry : resource.materials) {
                        auto& binding = entry.second;
                        const auto path = std::filesystem::absolute(std::filesystem::u8path(binding.path)).lexically_normal();
                        if (const auto it = batch.materials.find(path); it != batch.materials.end()) {
                            binding.snapshot = it->second;
                            binding.fingerprint = "live-" + std::to_string(batch.generation);
                        }
                    }
                }
                incoming = owner.make(descriptor, true, batch.directory.u8string(), batch.directoryLease);
            }
            return incoming->prepare(nullptr, 2.0, true, nullptr);
        }
        bool stillApplicable() const override {
            return slot.view == source && !slot.view->pendingExtent.width;
        }
        void publish() override {
            auto& previous = slot.view;
            if (resolve) {
                auto directory = batch.directory.u8string();
                previous->surface.output->publishResolve(std::move(resolve), owner.retiredPrograms,
                                                         previous->lastRenderSubmission);
                previous->shaderLease = batch.directoryLease;
                previous->context.shaderDirectory = std::move(directory);
                previous->requested = true;
                return;
            }
            incoming->inheritCamera(*previous);
            incoming->renderCount = previous->renderCount;
            incoming->submittedRenderCount = previous->submittedRenderCount;
            if (previous->lastUse > owner.completed) owner.retired.push_back(previous);
            previous = std::move(incoming);
        }
    };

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
    // Device and view properties survive. Primary attachments, recorder,
    // per-frame counters and load-only caches belong to their caller.
    static_cast<RenderFrameBindings&>(base) = {};
    base.preparedMeshes = nullptr;
    base.sceneViewPreparation = nullptr;
    base.rendererProfile = nullptr;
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
        slot.view = state_->make(descriptor, deferLoad);
        const auto handle = (static_cast<std::uint64_t>(slot.generation) << 32) | i;
        auto settings = RenderReloadSettings::development(std::filesystem::u8path(state_->base.shaderDirectory));
        try { if (settings.enabled()) watch(handle, std::move(settings)); }
        catch (...) { slot.view.reset(); throw; }
        return handle;
    }}throw std::runtime_error("Render view capacity exhausted");
}
void RenderViewService::watch(RenderViewHandle handle, RenderReloadSettings options) {
    auto& slot = state_->slot(handle);
    if (!options.enabled()) { slot.reload.reset(); return; }
    if (options.binaryRoot.empty()) options.binaryRoot = std::filesystem::u8path(state_->base.shaderDirectory);
    options.retainAllBinaries = true;
    for (const auto& resource : slot.view->descriptor.scene.resources)
        for (const auto& entry : resource.materials) {
            const auto path = std::filesystem::u8path(entry.second.path);
            if (path.extension() == ".azurematerial") options.materials.push_back(path);
        }
    slot.reload = std::make_unique<RenderReloadService>(std::move(options),
        [owner = state_.get(), &slot](const RenderReloadBatch& batch) {
            return std::make_unique<State::Reload>(*owner, slot, batch);
        });
}
const RenderReloadService* RenderViewService::reload(RenderViewHandle handle) const {
    return state_->slot(handle).reload.get();
}
bool RenderViewService::prepare(RenderViewHandle handle, decltype(RenderContext::preparedMeshes) meshes,
                                double budgetMs, bool backgroundPipelines, SceneViewPreparation* preparation) {
    auto& slot = state_->slot(handle);
    if (!slot.view->prepare(meshes, budgetMs, backgroundPipelines, preparation)) return false;
    state_->applyResize(slot);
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
void RenderViewService::setCamera(RenderViewHandle handle, const std::array<float,3>& position,
                                  const std::array<float,3>& target) {
    state_->slot(handle).view->setPose(position, target);
}
void RenderViewService::setCamera(RenderViewHandle handle, const CameraViewDescriptor& camera) {
    state_->slot(handle).view->setCamera(camera);
}
void RenderViewService::schedule(RenderGraph& graph,const SceneFrameData& frame,const RenderContext& recording,std::uint64_t submission){
    state_->check();
    state_->candidate.begin(submission, state_->completed);
    try {
        for (std::size_t index = 0; index < state_->slots.size(); ++index) {
            auto& slot = state_->slots[index];
            if (slot.reload && slot.view->loaded && !slot.view->pendingExtent.width) slot.reload->poll();
            auto view = slot.view;
            if (!view || !view->loaded || !view->requested || view->pendingExtent.width) continue;

            // Register ownership before the first callback that can prepare history.
            const auto& pending = state_->pending.emplace_back(view, frame, recording, index);
            const auto& input = pending.input;
            // A camera edit during an extension callback belongs to the next frame.
            view->lastUse = std::max(view->lastUse, submission);
            view->requested = false;
            view->renderer->updateFrame(input.frame);
            const auto firstPass = graph.passes().size();
            const auto result = view->pipeline.renderFrame(input, graph);
            view->outputResource = result.output;
            view->outputSubmission = submission;

            const auto owner = graph.addPass("view-owner-" + std::to_string(index),
                                             [lease = pending.graph] { lease->owner.reset(); });
            for (auto pass = firstPass; pass < owner; ++pass)
                graph.dependsOn(owner, static_cast<RenderGraph::PassId>(pass));
            ++view->renderCount;
        }
        state_->candidate.declared(!state_->pending.empty());
    } catch (...) {
        state_->candidate.declared(!state_->pending.empty());
        cancel(submission);
        throw;
    }
}
bool RenderViewService::submitted(std::uint64_t submission) noexcept {
    if (!state_->scheduled(submission)) return false;
    for (const auto& pending : state_->pending)
        if (pending.graph->owner) return false;
    state_->candidate.submitted();
    for (const auto& pending : state_->pending) {
        pending.view->pipeline.submitted(pending.input, submission);
        pending.view->lastRenderSubmission=submission;++pending.view->submittedRenderCount;
    }
    state_->pending.clear();
    return true;
}
bool RenderViewService::cancel(std::uint64_t submission) noexcept {
    if (!state_->scheduled(submission)) return false;
    state_->candidate.canceled();
    for (const auto& pending : state_->pending) {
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
    state_->pending.clear();
    // Views released during declaration may now lack any outstanding GPU reader.
    state_->collectRetired();
    return true;
}
void RenderViewService::complete(std::uint64_t submission){
    state_->check();
    state_->completed = std::max(state_->completed, submission);
    state_->candidate.complete(state_->completed);
    state_->retiredPrograms.complete(state_->completed);
    for (auto& slot : state_->slots) state_->applyResize(slot);
    state_->collectRetired();
}
VkImageView RenderViewService::sample(RenderViewHandle handle,std::uint64_t submission){
    auto& view=*state_->slot(handle).view;
    if(!view.renderCount || submission==0 || submission<=state_->completed)throw std::invalid_argument("Render view sampling requires a rendered output and pending submission");
    if (view.pendingExtent.width || !view.outputSubmission) return VK_NULL_HANDLE;
    state_->candidate.sampled(submission);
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
    slot.reload.reset();
    slot.view.reset();++slot.generation;
}
std::uint64_t RenderViewService::lastUseSubmission(RenderViewHandle handle) const {
    return state_->slot(handle).view->lastUse;
}
nlohmann::json RenderViewService::describe(RenderViewHandle handle) const{
    const auto& view = *state_->slot(handle).view;
    const auto* msaa = view.surface.sampling.multisample();
    const auto* temporal = view.surface.sampling.temporal();
    return {{"schemaVersion",1},
        {"retiredPrograms",state_->retiredPrograms.pending()},
        {"textureUploadFrames",view.uploadFrames},{"textureUploadBytes",view.uploadedBytes},
        {"peakTextureUploadBytes",view.peakUploadBytes},
        {"features",view.descriptor.featureIds ? nlohmann::json(*view.descriptor.featureIds) : nlohmann::json(nullptr)},{"extent",{view.descriptor.extent.width,view.descriptor.extent.height}},
        {"sceneExtent",{view.context.renderExtent.width,view.context.renderExtent.height}},{"antiAliasing",view.descriptor.settings.antiAliasing},
        {"frameExtent",{view.frame.swapchainWidth,view.frame.swapchainHeight}},
        {"projectionExtent",{view.frame.projectionExtent.width,view.frame.projectionExtent.height}},
        {"renderCameraPosition",view.frame.camera.view.position},{"renderCameraTarget",view.frame.camera.view.target},{"cameraPosition",view.camera().position},{"cameraTarget",view.camera().target},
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
