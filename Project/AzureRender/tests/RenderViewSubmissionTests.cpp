#include "render/RenderViewService.hpp"
#include "rhi/NullRhi.hpp"
#include <iostream>
using namespace azurerender;
struct Probe {
    unsigned recordings=0,commits=0,cancels=0;
    std::uint64_t serial=0;
    bool fail=false;
    bool failUpdate=false,failDeclaration=false;
    bool clearStencil=false;
    unsigned preparationSlices=0;
    decltype(RenderContext::preparedMeshes) expectedMeshes=nullptr;
    std::shared_ptr<const scene::SceneDescription> scene;
    CameraViewDescriptor camera;
};
class ProbeRenderer final:public ISceneRenderer {
public:
    explicit ProbeRenderer(std::shared_ptr<Probe> p):p_(std::move(p)){}
    std::string_view name()const noexcept override{return "submission-probe";}
    SceneRendererCapabilities capabilities()const override{return {false,false,{"Beauty"}};}
    void onLoad(const RenderContext& context)override{
        if(!context.scenePassDescription||context.scenePassDescription->depthAttachment!=1
            ||!context.sceneDepthImage||!context.sceneDepthView||!context.sceneColorImages[0]
            ||!context.sceneColorImages[1]||!context.sceneColorImages[2])throw std::logic_error("Independent view borrowed targets incomplete");
        source_=context.scenePassDescription;depth_=context.sceneDepthImage;
        p_->clearStencil=source_->attachments.at(source_->depthAttachment).clearStencil;
    }
    void onUnload(const RenderContext&)override{}
    bool prepareLoad(const RenderContext& context,double budgetMs)override{
        if(context.preparedMeshes!=p_->expectedMeshes||budgetMs!=4.0)
            throw std::logic_error("Deferred view must borrow the caller's prepared meshes for each slice");
        if(++p_->preparationSlices<2)return false;
        onLoad(context);return true;
    }
    void onSwapchainRecreate(const RenderContext&)override{}
    void updateFrame(const SceneFrameData& frame) override {
        p_->scene = frame.sceneSnapshot;
        p_->camera = frame.camera.view;
        if (p_->failUpdate) throw std::runtime_error("Injected view update failure");
    }
    void registerViewPasses(RenderGraph& graph, const SceneGraphResources& resources,
                            const RenderContext& context, RenderGraphBlackboard& board) override {
        ISceneRenderer::registerViewPasses(graph, resources, context, board);
        if (p_->failDeclaration) throw std::runtime_error("Injected view declaration failure");
    }
    void recordScene(const RenderContext& context)override{
        if(context.preparedMeshes)throw std::logic_error("Recording retained a borrowed mesh cache");
        if(context.scenePassDescription!=source_||context.sceneDepthImage!=depth_)throw std::logic_error("Borrowed view target identity changed during recording");
        ++p_->recordings;if(p_->fail)throw std::runtime_error("Injected recording failure");
    }
    void onFrameSubmitted(std::uint64_t serial)noexcept override{++p_->commits;p_->serial=serial;}
    void onFrameAbandoned()noexcept override{++p_->cancels;}
private:std::shared_ptr<Probe> p_;std::shared_ptr<const rhi::RenderPassDesc> source_;VkImage depth_{};
};
void checkSubmission(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void checkViewDepth(RenderContext base, bool stencil) {
    base.depthFormat=VK_FORMAT_D32_SFLOAT_S8_UINT;
    auto pass=std::make_shared<rhi::RenderPassDesc>();
    pass->depthAttachment=0;
    pass->attachments={{base.depthFormat,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true,true,true}};
    pass->attachments[0].clearStencil=stencil;
    base.scenePassDescription=pass;
    std::shared_ptr<Probe> probe;
    RenderViewService service(base,[&](const std::string&){
        probe=std::make_shared<Probe>();
        return std::make_unique<ProbeRenderer>(probe);
    },[]{});
    RenderViewDescriptor descriptor;
    descriptor.rendererId="probe";
    const auto handle=service.createDeferred(descriptor);
    checkSubmission(!service.prepare(handle,nullptr,4.0) && service.prepare(handle,nullptr,4.0),
        "Deferred preparation must reach the view renderer");
    for (unsigned serial=1;serial<=2;++serial) {
        if (serial==2) service.resize(handle,{80,48});
        service.request(handle);
        RenderGraph graph;
        SceneFrameData frame;
        service.schedule(graph,frame,base,serial);
        checkSubmission(probe->clearStencil==stencil,"Deferred and resized views must preserve the parent stencil policy");
        unsigned checked=0;
        for (const auto& resource:graph.resources()) {
            if (resource.name!="view-0-1" && resource.name!="view-0-3") continue;
            const VkImageAspectFlags expected=VK_IMAGE_ASPECT_DEPTH_BIT |
                (resource.name=="view-0-1" ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
            checkSubmission(resource.initial.aspectMask==expected,"Scene and shadow depth must use their own barrier aspects");
            ++checked;
        }
        checkSubmission(checked==2,"Scene and shadow depth resources must both be present");
        std::string error;
        checkSubmission(graph.compile(error),"View depth graph must compile");
        graph.execute(base.commands);
        checkSubmission(service.submitted(serial),"View depth submission");
        service.complete(serial);
    }
    service.release(handle);
}
class SampleViewProbe final : public ISceneRenderer {
public:
    SampleViewProbe(unsigned expected, bool stencil):samples_(expected),stencil_(stencil){}
    std::string_view name() const noexcept override { return "view-sample-probe"; }
    SceneRendererCapabilities capabilities() const override {
        SceneRendererCapabilities result{true,true,{"Beauty"}};
        result.supportsMultisampleShading=true;
        return result;
    }
    void onLoad(const RenderContext& context) override { verify(context); }
    void onUnload(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext& context) override { verify(context); }
private:
    void verify(const RenderContext& context) const {
        checkSubmission(static_cast<unsigned>(context.rasterizationSamples)==samples_ && context.sceneFramebuffer &&
                        context.sceneRenderPass,"Preview view must bind the requested sample policy");
        const bool single=samples_==1;
        checkSubmission(bool(context.sceneDepthImage)==single && bool(context.sceneDepthView)==single &&
                        bool(context.sceneDepthAttachmentView)==single,"Resolve depth cannot be borrowed by MSAA");
        for(unsigned i=0;i<3;++i)
            checkSubmission(bool(context.sceneColorImages[i])==single && bool(context.sceneColorViews[i])==single,
                            "Resolve colors cannot be borrowed by MSAA");
        const auto& pass=context.scenePassDescription;
        checkSubmission(bool(pass)==(single || stencil_),"Scene pass borrowing policy");
        if(pass) {
            checkSubmission(pass->depthAttachment==1 && pass->attachments.size()==4 &&
                            pass->attachments[1].clearStencil==stencil_,"Stencil source policy");
            for(const auto& attachment:pass->attachments)
                checkSubmission(static_cast<unsigned>(attachment.samples)==samples_,"Scene attachment sample count");
        }
    }
    unsigned samples_;
    bool stencil_;
};

void checkViewSamples(RenderContext base, rhi::NullRhi& backend) {
    constexpr auto one=VK_SAMPLE_COUNT_1_BIT, two=VK_SAMPLE_COUNT_2_BIT, four=VK_SAMPLE_COUNT_4_BIT;
    const auto originalSamples=backend.supportedSamples;
    const auto originalShading=backend.sampleShadingSupported;
    backend.sampleShadingSupported=true;
    base.descriptorLimits.standardSampleLocations=VK_TRUE;
    base.maxFramesInFlight=2;
    // A view cannot inherit the parent target's sample count or destination views.
    base.sceneDepthAttachmentView=reinterpret_cast<VkImageView>(1);
    base.sceneColorViews.fill(reinterpret_cast<VkImageView>(2));
    base.rasterizationSamples=four;
    auto exercise=[&](RenderViewDescriptor descriptor, VkFormat depth, bool stencil,
                      VkSampleCountFlags available, unsigned expected, const char* fallback) {
        backend.supportedSamples=available;
        base.depthFormat=depth;
        auto pass=std::make_shared<rhi::RenderPassDesc>();
        pass->depthAttachment=0;
        pass->attachments={{depth,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true,true,true}};
        pass->attachments[0].clearStencil=stencil;
        base.scenePassDescription=pass;
        const auto live=backend.allocator().statistics().liveImages;
        RenderViewService service(base,[&](const std::string&){
            return std::make_unique<SampleViewProbe>(expected,stencil);
        },[]{});
        const auto handle=service.createDeferred(descriptor);
        checkSubmission(service.prepare(handle,nullptr,4.0),"MSAA deferred preparation");
        for(unsigned serial=1;serial<=3;++serial){
            if(serial==3) service.resize(handle,{83,47});
            if(serial!=2) service.request(handle);
            base.currentFrame=(serial-1)%2;
            RenderGraph graph;
            SceneFrameData frame;
            service.schedule(graph,frame,base,serial);
            const auto data=service.describe(handle);
            const bool requested=descriptor.settings.antiAliasing==4;
            const bool enabled=expected>1;
            checkSubmission(data.at("requestedRasterizationSamples")== (requested?descriptor.msaaSamples:1u) &&
                            data.at("rasterizationSamples")==expected &&
                            data.at("multisampleStencil")==descriptor.multisampleStencil,
                            "Request and actual samples must be reported separately");
            if(requested)
                checkSubmission(data.at("multisampleSpatialMode")== (enabled?0:1),"Only fallback applies edge filtering");
            else checkSubmission(data.at("multisampleSpatialMode").is_null(),"No MSAA request");
            const auto reason=data.at("multisampleFallback").get<std::string>();
            checkSubmission(fallback ? reason.find(fallback)!=std::string::npos : reason.empty(),
                            "Unsupported requests need the matching fallback reason");
            const auto extent=data.at("sceneExtent").get<std::array<unsigned,2>>();
            const auto stride=depth==VK_FORMAT_D32_SFLOAT_S8_UINT?21u:17u;
            const auto bytes=enabled ? std::uint64_t(extent[0])*extent[1]*stride*expected*2u : 0;
            checkSubmission(data.at("multisampleBytes")==bytes && data.at("multisampleSourceSlots")== (enabled?2:0),
                            "Dual-slot MSAA must match the view dimensions and sample count");
            unsigned resolves=0;
            for(const auto& step:graph.passes()) if(step.name=="view-multisample-0") ++resolves;
            checkSubmission(resolves==unsigned(enabled),"One resolve for either supported sample count");
            std::string error;
            checkSubmission(graph.compile(error),"View MSAA graph must compile");
            if(serial==1){
                checkSubmission(service.cancel(serial),"Cancel before submission and retry on another slot");
                continue;
            }
            graph.execute(base.commands);
            checkSubmission(service.submitted(serial),"View MSAA submission");
            service.complete(serial);
        }
        service.release(handle);
        checkSubmission(backend.allocator().statistics().liveImages==live,"MSAA and fallback views retire all images");
    };
    RenderViewDescriptor view;
    view.rendererId="sample-probe";
    view.settings.antiAliasing=4;
    constexpr auto d=VK_FORMAT_D32_SFLOAT, ds=VK_FORMAT_D32_SFLOAT_S8_UINT;
    constexpr auto all=one|two|four;
    exercise(view,d,false,all,4,nullptr);
    exercise(view,ds,true,all,1,"Material stencil");
    view.multisampleStencil=true;
    exercise(view,ds,true,all,4,nullptr);
    view.msaaSamples=2;
    exercise(view,d,false,all,2,nullptr);
    exercise(view,ds,true,all,2,nullptr);
    exercise(view,ds,false,all,2,nullptr);
    exercise(view,ds,true,one|four,1,"Scene format");
    backend.sampleShadingSupported=false;
    exercise(view,d,false,all,1,"Device lacks");
    backend.sampleShadingSupported=true;
    view.msaaSamples=3;
    exercise(view,d,false,all,1,"two or four samples");
    view.settings.antiAliasing=1;
    exercise(view,ds,true,all,1,nullptr);
    backend.supportedSamples=originalSamples;
    backend.sampleShadingSupported=originalShading;
}
void checkRetirement(RenderContext base) {
    unsigned waits = 0;
    for (unsigned state = 0; state != 4; ++state) {
        auto probe = std::make_shared<Probe>();
        {
            RenderViewService views(base, [&](const auto&) { return std::make_unique<ProbeRenderer>(probe); },
                                    [&] { ++waits; });
            RenderViewDescriptor desc;
            desc.rendererId = "probe";
            const auto handle = views.create(desc);
            if (state != 0) {
                views.request(handle);
                SceneFrameData frame;
                RenderGraph graph;
                views.schedule(graph, frame, base, 1);
                std::string error;
                if (!graph.compile(error)) throw std::runtime_error(error);
                graph.execute(base.commands);
                checkSubmission(views.submitted(1), "Missing view submission");
                if (state == 1) {
                    views.complete(1);
                    RenderGraph cached;
                    views.schedule(cached, frame, base, 2);
                    checkSubmission(views.sampleForGraph(handle, cached, 2).has_value(), "Static view reader");
                    checkSubmission(views.cancel(2), "Cancel static view reader");
                    views.resize(handle, {96, 64});
                    checkSubmission(!views.sampleForGraph(handle, cached, 3), "New target needs a first render");
                }
                if (state == 2) views.release(handle);
            }
        }
        checkSubmission(waits == (state > 1 ? state - 1 : 0), "Only unfinished view readers may require waiting");
    }
}

// A rejected camera invalidates the whole candidate graph, including cameras
// which already queued passes. Discard the graph before scheduling the retry.
void checkPartialScheduling(RenderContext& base, bool duringUpdate) {
    std::vector<std::shared_ptr<Probe>> probes;
    unsigned waits = 0;
    {
        RenderViewService views(base, [&](const std::string&) {
            probes.push_back(std::make_shared<Probe>());
            return std::make_unique<ProbeRenderer>(probes.back());
        }, [&] { ++waits; });
        RenderViewDescriptor desc;
        desc.rendererId = "probe";
        const auto first = views.create(desc);
        const auto second = views.create(desc);
        const auto third = views.create(desc);
        const std::array handles{first, second, third};
        auto& inject = duringUpdate ? probes[1]->failUpdate : probes[1]->failDeclaration;
        SceneFrameData frame;
        for (unsigned attempt = 0; attempt != 2; ++attempt) {
            const auto serial = 2 * attempt + 1;
            for (auto handle : handles) views.request(handle);
            inject = true;
            bool rejected = false;
            try {
                RenderGraph graph;
                views.schedule(graph, frame, base, serial);
            } catch (const std::runtime_error& error) {
                rejected = std::string(error.what()) == (duringUpdate ? "Injected view update failure"
                                                                     : "Injected view declaration failure");
            }
            checkSubmission(rejected && !views.submitted(serial), "Failed camera cannot publish a partial graph");
            checkSubmission(probes[0]->cancels == attempt + 1 && probes[1]->cancels == attempt + 1 &&
                            !probes[2]->cancels, "Roll back each started camera once, including the one that threw");
            checkSubmission(!views.cancel(serial), "An outer cancellation must not notify cameras twice");
            inject = false;
            RenderGraph retry;
            for (auto handle : handles) {
                const auto state = views.describe(handle);
                checkSubmission(state.at("renderCount") == attempt && state.at("submittedRenderCount") == attempt &&
                                state.at("lastRenderSubmission") == serial - 1, "Restore the previous submission");
                checkSubmission(views.sampleForGraph(handle, retry, serial + 1).has_value() == (attempt != 0),
                                "A rejected batch may only expose its last committed output");
            }
            views.schedule(retry, frame, base, serial + 1);
            std::string error;
            if (!retry.compile(error)) throw std::runtime_error(error);
            retry.execute(base.commands);
            checkSubmission(views.submitted(serial + 1), "Every requested camera must retry after a rejected batch");
            for (const auto& probe : probes)
                checkSubmission(probe->serial == serial + 1 && probe->commits == attempt + 1 &&
                                probe->recordings == attempt + 1, "No partial commit or duplicate recording");
            views.complete(serial + 1);
        }
        for (auto handle : handles) views.release(handle);
    }
    checkSubmission(!waits, "Rejected candidates require no device wait");
}

int main(int argc,char** argv)try{
    if(argc!=2)throw std::invalid_argument("Expected shader directory");
    rhi::NullRhi rhi;rhi::NullCommandRecorder commands;RenderContext base;
    base.rhi=&rhi;base.allocator=&rhi.allocator();base.device=reinterpret_cast<VkDevice>(1);base.commands=&commands;
    base.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;base.depthFormat=VK_FORMAT_D32_SFLOAT;
    base.normalFormat=VK_FORMAT_R8G8B8A8_UNORM;base.shadowFormat=VK_FORMAT_D32_SFLOAT;base.shaderDirectory=argv[1];
    checkRetirement(base);
    checkPartialScheduling(base, true);
    checkPartialScheduling(base, false);
    checkViewDepth(base,false);
    checkViewDepth(base,true);
    checkViewSamples(base,rhi);
    checkSubmission(!rhi.allocator().statistics().liveImages,"Resized depth-stencil targets must retire");
    std::vector<std::shared_ptr<Probe>> probes;
    RenderViewService service(base,[&](const std::string&){auto p=std::make_shared<Probe>();probes.push_back(p);return std::make_unique<ProbeRenderer>(p);},[]{});
    RenderViewDescriptor descriptor;descriptor.rendererId="probe";
    const auto a=service.create(descriptor);
    descriptor.useFrameScene=true;
    const auto b=service.createDeferred(descriptor);
    std::map<std::string,std::shared_ptr<const LoadedAsset>> meshes;
    probes[1]->expectedMeshes=&meshes;
    service.request(b);
    SceneFrameData loadingFrame;
    RenderGraph loading;
    checkSubmission(!service.prepare(b,&meshes,4.0),"View can yield while the level loads");
    service.schedule(loading,loadingFrame,base,1);
    checkSubmission(!service.sampleForGraph(b,loading,1)&&probes[1]->recordings==0,
        "Unprepared view cannot participate in the frame graph");
    checkSubmission(service.prepare(b,&meshes,4.0)&&service.prepare(b,&meshes,4.0)&&probes[1]->preparationSlices==2,
        "View preparation resumes and completes exactly once");
    SceneFrameData frame;std::string error;service.request(a);service.request(b);
    frame.sceneSnapshot=std::make_shared<const scene::SceneDescription>();
    CameraViewDescriptor camera;
    camera.position={1,2,3};camera.target={1,2,2};camera.fov=.61F;
    service.setCamera(b,camera);
    RenderGraph first;service.schedule(first,frame,base,2);
    const auto resolved=service.sampleForGraph(b,first,2);
    checkSubmission(resolved&&resolved->view&&first.resources().at(resolved->resource).name=="view-1-ldr",
        "A rendered view supplies its resolved image to the same graph");
    const auto composite=first.addPass("game-composite");
    first.use(composite,resolved->resource,RenderGraphUsage::Sampled,false);
    checkSubmission(probes[0]->scene!=frame.sceneSnapshot&&probes[1]->scene==frame.sceneSnapshot&&
        probes[1]->camera.fov==camera.fov&&probes[1]->camera.position==camera.position,
        "A live view follows the frame scene and uses its dedicated projection");
    checkSubmission(!service.submitted(2)&&probes[0]->commits==0,"Scheduling cannot publish history");
    checkSubmission(first.compile(error),"Submission graph compiles");first.execute(&commands);
    checkSubmission(probes[0]->commits==0,"Recording cannot publish history");
    bool otherThreadResult=true;std::thread otherThread([&]{otherThreadResult=service.submitted(2);});otherThread.join();
    checkSubmission(!otherThreadResult&&probes[0]->commits==0,"Commit notifications require the owner thread");
    checkSubmission(service.submitted(2)&&probes[0]->serial==2&&probes[1]->serial==2,"Successful submit publishes both rendered views");
    checkSubmission(!service.submitted(2),"Duplicate submit is rejected");service.complete(2);
    checkSubmission(service.describe(a).at("lastRenderSubmission")==2&&service.describe(a).at("submittedRenderCount")==1,
        "Diagnostics report accepted submissions separately from scheduling");
    service.request(b);RenderGraph skipped;service.schedule(skipped,frame,base,9);
    const auto frozen=service.sampleForGraph(a,skipped,9);
    checkSubmission(frozen&&frozen->view&&skipped.resources().at(frozen->resource).initial.newLayout==
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,"A skipped view exposes its last submitted output");
    checkSubmission(skipped.compile(error),"Skipped view graph compiles");skipped.execute(&commands);service.submitted(9);service.complete(9);
    checkSubmission(probes[0]->commits==1&&probes[1]->commits==2&&probes[1]->serial==9,"Static views keep their own previous submission");
    service.request(a);probes[0]->fail=true;RenderGraph failed;service.schedule(failed,frame,base,10);checkSubmission(failed.compile(error),"Failure graph compiles");
    bool threw=false;try{failed.execute(&commands);}catch(const std::runtime_error&){threw=true;}
    checkSubmission(threw&&!service.submitted(10)&&service.cancel(10),"Failed recording can be canceled without committing history");
    checkSubmission(probes[0]->commits==1&&probes[0]->cancels==1,"Cancellation notifies only participating views");
    probes[0]->fail=false;RenderGraph retry;service.schedule(retry,frame,base,11);checkSubmission(retry.compile(error),"Retry graph compiles");retry.execute(&commands);
    service.release(a);checkSubmission(service.submitted(11)&&probes[0]->serial==11,"Retired owners receive the queued frame's commit");service.complete(11);
    service.request(b);RenderGraph discarded;service.schedule(discarded,frame,base,12);
    checkSubmission(service.cancel(12)&&!service.submitted(12),"Discarding an unexecuted graph leaves history untouched");
    RenderGraph recovered;service.schedule(recovered,frame,base,13);checkSubmission(recovered.compile(error),"Recovery graph compiles");recovered.execute(&commands);service.submitted(13);service.complete(13);
    checkSubmission(probes[1]->commits==3&&probes[1]->cancels==1,"Canceled request is restored for retry");
    // Discarded graphs retain renderer leases until their callbacks are gone.
    failed=RenderGraph{};discarded=RenderGraph{};
    service.release(b);service.complete(13);checkSubmission(rhi.allocator().statistics().liveImages==0,"Submission leases retire without resource leaks");
    for (auto id : {"standard-3d", "layered-2d", "pathtracing", "depth-only"})
        RendererProfile::named(id).validate();
    bool invalid = false;
    try { RendererProfile{"invalid", {"depth-only", "display"}}.validate(); }
    catch (const std::invalid_argument&) { invalid = true; }
    checkSubmission(invalid, "Depth profile rejects color composition");
    RenderViewDescriptor depth;
    depth.rendererId="submission-probe";
    depth.profile=RendererProfile::named("depth-only");
    const auto handle=service.create(depth);
    checkSubmission(service.describe(handle).at("outputFormat")=="depth" &&
                    rhi.allocator().statistics().liveImages==5,"Depth sample skips display resources");
    service.request(handle);
    RenderGraph depthGraph;
    service.schedule(depthGraph,frame,base,14);
    const auto sample=service.sampleForGraph(handle,depthGraph,14);
    checkSubmission(sample && sample->layout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL &&
                    depthGraph.resources().at(sample->resource).name=="view-0-1","Direct depth sample");
    checkSubmission(depthGraph.compile(error), "Depth graph compiles");
    depthGraph.execute(&commands);
    checkSubmission(service.submitted(14),"Depth view submission");
    service.complete(14);
    RenderGraph later;
    const auto cached=service.sampleForGraph(handle,later,15);
    checkSubmission(cached && cached->view==sample->view && cached->layout==sample->layout &&
                    later.resources().at(cached->resource).initial.newLayout==sample->layout,
                    "Cached depth retains layout");
    service.release(handle);
    service.complete(15);
    checkSubmission(!rhi.allocator().statistics().liveImages,"Depth view retires with its last reader");
    std::cout<<"Render view submission contract passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
