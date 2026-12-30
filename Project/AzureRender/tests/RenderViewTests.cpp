#include "render/SceneRenderExtent.hpp"
#include "render/RenderTargetPool.hpp"
#include "render/OffscreenSurface.hpp"
#include "render/features/shadows/DirectionalShadowTarget.hpp"
#include <algorithm>
#include "foundation/SettingRegistry.hpp"
#include "render/RenderViewService.hpp"
#include "rhi/NullRhi.hpp"
#include "scenes/SampleSceneRenderer.hpp"
#include "render/ColorGradingLut.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
template<class F>void reject(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}require(failed,"Invalid view use must be rejected");}
void checkCameraAttachments() {
    rhi::NullRhi backend;
    rhi::NullRhi foreign;
    auto& memory = backend.allocator();
    const auto count = [&](const char* name) {
        return std::count_if(backend.calls.begin(), backend.calls.end(), [&](const auto& call) {
            return call.name == name;
        });
    };
    require(RenderTargetPool::depthFormat(backend) == VK_FORMAT_D32_SFLOAT, "Prefer unpadded depth");
    backend.unavailableSampledFormats.insert(VK_FORMAT_D32_SFLOAT);
    require(RenderTargetPool::depthFormat(backend) == VK_FORMAT_D32_SFLOAT_S8_UINT, "Reject unsampleable depth");
    backend.unavailableSampledFormats.insert(VK_FORMAT_D32_SFLOAT_S8_UINT);
    require(RenderTargetPool::depthFormat(backend, true) == VK_FORMAT_D24_UNORM_S8_UINT, "Stencil fallback");
    backend.unavailableSampledFormats.insert(VK_FORMAT_D24_UNORM_S8_UINT);
    reject([&] { RenderTargetPool::depthFormat(backend); });
    backend.unavailableSampledFormats.clear();

    const ShadowTargetLayout shadow{VK_FORMAT_D32_SFLOAT, 256, 2, MainLightShadowFilter::Tent3, true};
    const auto pass = DirectionalShadowTarget::describe(shadow.format);
    require(pass.depthAttachment == 0 && pass.dependencies.size() == 2 &&
            (pass.dependencies[0].srcStageMask & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) &&
            (pass.dependencies[1].dstStageMask & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) &&
            !pass.dependencies[0].dependencyFlags && !pass.dependencies[1].dependencyFlags,
            "Atlas reads and writes must cover the whole image");
    const auto sampler = DirectionalShadowTarget::samplerDescription();
    require(sampler.borderColor == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE &&
            sampler.addressU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER &&
            sampler.addressV == sampler.addressU, "Outside a shadow tile is lit");
    backend.framebufferFailureAfter = 0;
    reject([&] { DirectionalShadowTarget failed(backend, memory, shadow); });
    require(memory.statistics().liveImages == 0 && count("destroyRenderPass") == 1 &&
            count("destroyImageView") == 1 && count("destroySampler") == 1, "Shadow rollback");
    {
        DirectionalShadowTarget first(backend, memory, shadow), second(backend, memory, shadow);
        RenderContext a, b;
        first.bind(a);
        second.bind(b);
        require(a.shadowImage && a.shadowImage != b.shadowImage && a.shadowFramebuffer != b.shadowFramebuffer &&
                a.shadowCascadeCount == 2 && a.shadowMapSize == 256 && a.mainLightShadowFilter == shadow.filter,
                "Separate cameras must not alias shadow targets");
    }
    RenderTargetLayout layout{{64, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT,
                              VK_FORMAT_R8G8B8A8_UNORM, true};
    RenderTargetPool::RasterPass raster;
    {
        RenderTargetPool pool(backend, memory, layout, 3);
        backend.framebufferFailureAfter = 1;
        reject([&] { pool.prepareRasterPass(true); });
        require(!pool.at(0).framebuffer && !pool.at(1).framebuffer &&
                count("createFramebuffer") == count("destroyFramebuffer"), "Discard incomplete framebuffer sets");
        raster = pool.prepareRasterPass(true);
        reject([&] { pool.prepareRasterPass(true); });
        require(!raster->matches(foreign, layout, true) && !raster->matches(backend, layout, false),
                "Reject a foreign device or different stencil policy");
        const auto& desc = *raster->description();
        require(desc.attachments.size() == 4 && desc.attachments.at(1).clearStencil &&
                desc.attachments[3].format == VK_FORMAT_R8_UNORM && desc.dependencies.size() == 2,
                "Scene attachments and external dependencies");
        RenderContext view;
        pool.at(2).bind(view);
        require(view.sceneFramebuffer && view.sceneFramebuffer != pool.at(0).framebuffer &&
                view.sceneDepthAttachmentView == pool.at(2).stencilView, "Bind matching frame slot");
    }
    require(memory.statistics().liveImages == 0 && count("createRenderPass") == count("destroyRenderPass") + 1,
            "Only the reusable render pass survives a viewport resize");
    {
        layout.extent = {48, 24};
        RenderTargetPool resized(backend, memory, layout, 1);
        reject([&] { resized.prepareRasterPass(false, raster); });
        require(resized.prepareRasterPass(true, raster) == raster, "Reuse the compatible scene pass");
        raster.reset();
    }
    {
        const auto before = count("createSampler");
        RenderContext view;
        view.rhi = &backend;
        view.allocator = &memory;
        view.sceneColorFormat = layout.color;
        view.depthFormat = view.shadowFormat = VK_FORMAT_D32_SFLOAT;
        RenderViewDescriptor camera;
        camera.settings.antiAliasing = 0;
        view.renderSettings = &camera.settings;
        OffscreenSurface surface;
        surface.open(view, camera, RendererProfile::named("depth-only"), SceneRendererCapabilities{});
        require(!surface.output && surface.sampleView() == view.sceneDepthView &&
                view.shadowMapSize == 1 && !view.shadowCascadeCount && view.shadowSampler &&
                count("createSampler") == before + 1, "Depth output has no colour sampling resources");
    }
    require(memory.statistics().liveImages == 0 && count("createRenderPass") == count("destroyRenderPass") &&
            count("createFramebuffer") == count("destroyFramebuffer") &&
            count("createImageView") == count("destroyImageView") &&
            count("createSampler") == count("destroySampler"), "Camera attachment lifetime");
}

void checkSceneRenderExtent() {
    RenderSettings settings;
    require(settings.scalePercent == 100, "Default scene scale preserves native rendering");
    auto expect = [&](unsigned width, unsigned height, unsigned x, unsigned y) {
        const auto actual = resolveSceneRenderExtent(width, height, settings);
        require(actual.width == x && actual.height == y, "Unexpected physical scene dimensions");
    };
    for (unsigned mode = 0; mode <= 4; ++mode) {
        settings.antiAliasing = mode;
        const auto factor = mode == 2 ? 2U : 1U;
        for (auto percent : {35U, 50U, 75U, 100U}) {
            settings.scalePercent = percent;
            expect(1920, 1080, 1920 * percent / 100 * factor, 1080 * percent / 100 * factor);
        }
    }
    settings.antiAliasing = 3;
    settings.scalePercent = 35;
    expect(1, 2, 1, 1);
    expect(101, 103, 35, 36);
    settings.scalePercent = 50;
    expect(65, 99, 33, 50);
    settings.antiAliasing = 2;
    expect(65, 99, 66, 100);
    reject([&]{ (void)resolveSceneRenderExtent(65, 99, settings, 99); });
    settings.scalePercent = 100;
    const auto edge = resolveSceneRenderExtent(2048, 2048, settings, 4096);
    require(edge.width == 4096 && edge.height == 4096, "Exact device limit is legal");
    reject([&]{ (void)resolveSceneRenderExtent(2049, 1, settings, 4096); });
    reject([&]{ (void)resolveSceneRenderExtent(1, UINT32_MAX, settings); });
    settings.antiAliasing = 0;
    expect(UINT32_MAX, 1, UINT32_MAX, 1);
    reject([&]{ (void)resolveSceneRenderExtent(0, 64, settings); });
    reject([&]{ (void)resolveSceneRenderExtent(64, 0, settings); });
    settings.scalePercent = 35;
    reject([&]{ (void)resolveSceneRenderExtent(4097, 1, settings, 4096); });
    for (auto invalid : {0U, 34U, 101U, UINT32_MAX}) {
        settings.scalePercent = invalid;
        reject([&]{ (void)resolveSceneRenderExtent(1920, 1080, settings); });
        reject([&]{ validateRenderSettings(settings); });
    }
    SettingRegistry registry;
    registerRenderSettings(registry);
    constexpr auto key = "render.scalePercent";
    require(registry.get(key) == 100, "Registered scale defaults to native");
    registry.start();
    for (auto invalid : {0, 34, 101})
        require(!registry.set(key, invalid, SettingSource::Console).passed, "Reject out-of-range scale");
    require(!registry.set(key, 50.5, SettingSource::Console).passed, "Reject fractional scale");
    require(!registry.set(key, true, SettingSource::Console).passed, "Reject boolean scale");
    require(registry.set(key, 35, SettingSource::Console).passed, "Accept minimum scale");
    registry.applyPending();
    require(registry.get(key) == 35, "Apply scene scale at a frame boundary");
    require(registry.reset(key, SettingSource::Console).passed, "Reset scale override");
    registry.applyPending();
    require(registry.get(key) == 100, "Reset restores native resolution");
}

int main(int argc,char** argv){try{
    checkCameraAttachments();
    checkSceneRenderExtent();
    require(argc==2,"Expected compiled shader directory");
    rhi::NullRhi rhi;rhi::NullCommandRecorder commands;RenderContext base;
    base.rhi=&rhi;base.allocator=&rhi.allocator();base.device=reinterpret_cast<VkDevice>(1);
    base.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;base.depthFormat=VK_FORMAT_D32_SFLOAT;
    base.normalFormat=VK_FORMAT_R8G8B8A8_UNORM;base.shadowFormat=VK_FORMAT_D32_SFLOAT;
    base.commands=&commands;
    base.shaderDirectory=argv[1];
    RenderViewService service(base,[](const std::string&){return std::make_unique<SampleSceneRenderer>();},[]{});
    RenderViewDescriptor descriptor;descriptor.rendererId="sample";descriptor.extent={256,128};
    descriptor.cameraPosition={2,1,3};const auto a=service.create(descriptor);
    const auto lutPath=std::filesystem::temp_directory_path()/("azure-view-lut-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".azlut");
    saveColorGradingLut(lutPath,makeIdentityColorGradingLut(4,ColorGradingInputDomain::LogC3FullLog));
    const auto removeLut=std::unique_ptr<void,std::function<void(void*)>>(reinterpret_cast<void*>(1),[&](void*){std::filesystem::remove(lutPath);});
    descriptor.settings.grade.lut.asset=lutPath.generic_u8string();
    descriptor.extent={128,256};descriptor.cameraPosition={-2,2,1};const auto b=service.create(descriptor);
    descriptor.settings.antiAliasing=2;
    const auto c=service.create(descriptor);reject([&]{service.create(descriptor);});
    require(service.describe(c).at("sceneExtent")==nlohmann::json({256,512}),"Supersampling scales the auxiliary scene extent while preserving its output extent");
    require(service.describe(c).at("extent")==nlohmann::json({128,256}),"Supersampling keeps the requested auxiliary output size");
    require(service.describe(c).at("antiAliasing")==2,"Auxiliary diagnostics report the consumed AA mode");
    descriptor.settings.antiAliasing=1;
    require(service.describe(a).at("cameraPosition")==nlohmann::json({2,1,3}),"Each view preserves its camera");
    require(service.describe(b).at("extent")==nlohmann::json({128,256}),"Each view preserves its extent");
    service.request(a);service.request(a);service.request(b);
    RenderGraph graph;SceneFrameData frame;service.schedule(graph,frame,base,1);
    require(service.describe(a).at("renderCameraPosition")==nlohmann::json({2,1,3}),"Renderer snapshot uses the independent preview camera");
    require(service.describe(b).at("renderCameraPosition")==nlohmann::json({-2,2,1}),"Preview cameras remain independent");
    std::string error;require(graph.compile(error),"Independent views must form a valid graph");graph.execute(&commands);
    require(service.submitted(1),"Recorded auxiliary views receive the successful submission");
    require(service.describe(a).at("renderCount")==1,"Repeated requests coalesce within one frame");
    require(service.describe(c).at("renderCount")==0,"A dormant view remains unscheduled");
    require(service.describe(a).at("colorImage")!=service.describe(b).at("colorImage"),"Independent views own different attachments");
    reject([&]{service.readPixels(a);});
    service.complete(1);
    require(service.readPixels(a).size()==131072,"A 256 by 128 view exposes tightly packed RGBA pixels after completion");
    require(service.describe(a).at("outputFormat")=="rgba8-linear","UI samples a resolved linear LDR output");
    require(service.describe(a).at("resolvedImage")!=service.describe(a).at("colorImage"),"HDR rendering and UI output have independent images");
    reject([&]{service.sample(c,2);});
    RenderGraph idle;service.schedule(idle,frame,base,2);require(idle.passes().empty(),"A completed static result causes no new render work");
    require(service.submitted(2),"A static result consumes no new history");
    service.sample(a,2);const auto live=rhi.allocator().statistics().liveImages;
    service.release(a);reject([&]{service.request(a);});service.complete(1);
    require(rhi.allocator().statistics().liveImages==live,"A sampled cached view survives until its use completes");
    service.complete(2);require(rhi.allocator().statistics().liveImages<live,"Completed sampling permits retirement");
    const auto replacement=service.create(descriptor);require(replacement!=a,"Reused slots carry a new generation");
    reject([&]{service.resize(b,{0,128});});service.resize(b,{320,180});service.request(b);
    RenderGraph resized;service.schedule(resized,frame,base,3);require(resized.compile(error),"Resized view graph is valid");resized.execute(&commands);
    require(service.submitted(3),"Resized rendering commits after recording");
    service.complete(3);require(service.describe(b).at("extent")==nlohmann::json({320,180}),"Only the requested view is resized");
    service.sample(b,4);service.resize(b,{400,200});
    require(service.sample(b,5)==VK_NULL_HANDLE,"Pending resize suspends sampling so old GPU uses can retire");
    RenderGraph pending;service.schedule(pending,frame,base,4);require(pending.passes().empty(),"In-flight resize preserves the current resources");
    require(service.submitted(4),"Pending resize does not submit a new rendered view");
    service.complete(4);RenderGraph finished;service.schedule(finished,frame,base,5);
    require(finished.compile(error),"Completed resize builds a valid graph");finished.execute(&commands);require(service.submitted(5),"Finished resize commits");service.complete(5);
    require(service.describe(b).at("extent")==nlohmann::json({400,200}),"Suspended sampling allows a requested resize to finish");
    service.release(b);service.release(c);service.release(replacement);service.complete(5);
    require(rhi.allocator().statistics().liveImages==0,"Released views leave no image allocations");
    RenderViewService another(base,[](const std::string&){return std::make_unique<SampleSceneRenderer>();},[]{});
    const auto fresh=another.create(descriptor);
    require(fresh!=a && fresh!=replacement,"Service replacement must preserve global handle invalidation");
    reject([&]{another.describe(a);});another.release(fresh);
    const auto beforeFailure=rhi.allocator().statistics().liveImages;
    RenderViewService broken(base,[](const std::string&)->std::unique_ptr<ISceneRenderer>{throw std::runtime_error("Renderer load failure");},[]{});
    reject([&]{broken.create(descriptor);});
    require(rhi.allocator().statistics().liveImages==beforeFailure,"Partial renderer creation releases every attachment");
    rhi.unavailableSampledFormats.insert(SpatialAntiAliasing::kLinearFormat);
    reject([&]{another.create(descriptor);});
    require(rhi.allocator().statistics().liveImages==beforeFailure,"Unsupported spatial AA format releases partially created view outputs");
    rhi.unavailableSampledFormats.clear();const auto recovered=another.create(descriptor);another.release(recovered);
    require(rhi.allocator().statistics().liveImages==beforeFailure,"A failed AA allocation leaves the view service reusable");
    auto temporalFallback=descriptor;temporalFallback.settings.antiAliasing=3;
    const auto unsupported=another.create(temporalFallback);
    require(another.describe(unsupported).at("temporalAvailable")==false,"A renderer without motion uses the observable spatial fallback");
    require(another.describe(unsupported).at("temporalFallback")=="Renderer does not provide motion vectors","Missing motion capability has a precise diagnostic");
    another.request(unsupported);RenderGraph fallbackGraph;another.schedule(fallbackGraph,frame,base,1);
    require(fallbackGraph.compile(error),"Unsupported temporal output forms a valid spatial graph");fallbackGraph.execute(&commands);
    require(another.submitted(1),"Fallback output participates in actual view submission");another.release(unsupported);another.complete(1);
    require(rhi.allocator().statistics().liveImages==beforeFailure,"Unsupported temporal output releases all view allocations");
    auto limitedBase=base;limitedBase.descriptorLimits.maxImageDimension2D=4096;
    RenderViewService limited(limitedBase,[](const std::string&){return std::make_unique<SampleSceneRenderer>();},[]{});
    auto large=descriptor;large.settings.antiAliasing=2;large.extent={3000,3000};
    reject([&]{limited.create(large);});
    require(rhi.allocator().statistics().liveImages==beforeFailure,"Oversized AA scene extents fail before allocating attachments");
    large.extent={2048,2048};const auto maximum=limited.create(large);limited.request(maximum);
    RenderGraph extentGraph;limited.schedule(extentGraph,frame,base,1);
    require(extentGraph.compile(error),"Physical supersampling dimensions form a valid graph");extentGraph.execute(&commands);
    require(limited.submitted(1),"Device-limit rendering receives its successful submission");
    require(limited.describe(maximum).at("frameExtent")==nlohmann::json({4096,4096}),"Renderers consume the physical AA scene dimensions in their per-frame uniforms");
    limited.release(maximum);limited.complete(1);
    require(rhi.allocator().statistics().liveImages==beforeFailure,"The device-limit boundary remains usable after an oversized AA request");
    SceneFrameData projectionProbe{};
    projectionProbe.swapchainWidth=883;
    projectionProbe.swapchainHeight=497;
    require(projectionProbe.projectionAspect()==883.F/497.F, "A standalone frame defaults to its raster");
    projectionProbe.projectionExtent={1280,720};
    require(projectionProbe.projectionAspect()==16.F/9.F, "The output lens is independent of rounded sampling");
    auto scaled = descriptor;
    scaled.settings.scalePercent = 35;
    scaled.extent = {1920,1080};
    const auto scaledView = limited.create(scaled);
    const auto verifyScaledView = [&](unsigned serial, unsigned w, unsigned h, unsigned x, unsigned y) {
        limited.request(scaledView);
        RenderGraph scaledGraph;
        limited.schedule(scaledGraph,frame,base,serial);
        require(scaledGraph.compile(error), "Scaled view graph must compile");
        scaledGraph.execute(&commands);
        require(limited.submitted(serial), "Scaled view must submit");
        const auto description = limited.describe(scaledView);
        require(description.at("extent") == nlohmann::json({w,h}), "View output keeps the requested size");
        require(description.at("projectionExtent") == nlohmann::json({w,h}), "Auxiliary projection follows its own output");
        require(description.at("sceneExtent") == nlohmann::json({x,y}) &&
                description.at("frameExtent") == nlohmann::json({x,y}), "Scene and frame extents must agree");
        limited.complete(serial);
    };
    verifyScaledView(2, 1920, 1080, 672, 378);
    limited.resize(scaledView, {101,103});
    verifyScaledView(3, 101, 103, 35, 36);
    limited.release(scaledView);
    require(rhi.allocator().statistics().liveImages==beforeFailure,"Scaled view resources must be released");
    std::cout<<"View isolation, demand scheduling, generation and sampled-resource retirement passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
