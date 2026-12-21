#include <algorithm>
#include "render/SceneMultisampling.hpp"
#include "rhi/NullRhi.hpp"
#include <iostream>
using namespace azurerender;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
template<class F> void reject(F operation){bool failed=false;try{operation();}catch(const std::exception&){failed=true;}check(failed,"Invalid target must reject");}
int main(int argc,char** argv)try{
    if(argc!=2)throw std::invalid_argument("Expected shaders");
    rhi::NullRhi backend;backend.supportedSamples=VK_SAMPLE_COUNT_1_BIT|VK_SAMPLE_COUNT_4_BIT;
    SceneMultisampleDestination destination{{reinterpret_cast<VkImage>(100),reinterpret_cast<VkImage>(102),reinterpret_cast<VkImage>(104)},
        {reinterpret_cast<VkImageView>(101),reinterpret_cast<VkImageView>(103),reinterpret_cast<VkImageView>(105)}};
    const auto create=[&](VkExtent2D extent,unsigned slots=2){return std::make_unique<SceneMultisampling>(backend,backend.allocator(),extent,VK_FORMAT_D32_SFLOAT,VK_FORMAT_R8G8B8A8_UNORM,SceneSecondaryResolve::Average,slots,std::vector{destination},argv[1]);};
    reject([&]{create({0,48});});reject([&]{create({100000,100000});});reject([&]{create({64,48},0);});reject([&]{create({64,48},3);});
    check(backend.calls.empty(),"Invalid dimensions and budget reject before RHI mutation");
    backend.supportedSamples=VK_SAMPLE_COUNT_1_BIT;reject([&]{create({64,48});});
    check(backend.calls.empty(),"Unsupported formats reject before allocation");backend.supportedSamples|=VK_SAMPLE_COUNT_4_BIT;
    const auto stencilTarget=[&](VkSampleCountFlagBits count){
        return std::make_unique<SceneMultisampling>(backend,backend.allocator(),VkExtent2D{64,48},
            VK_FORMAT_D32_SFLOAT_S8_UINT,VK_FORMAT_R8G8B8A8_UNORM,SceneSecondaryResolve::Average,2,
            std::vector{destination},argv[1],false,count);
    };
    reject([&]{stencilTarget(VK_SAMPLE_COUNT_2_BIT);});
    reject([&]{stencilTarget(VK_SAMPLE_COUNT_1_BIT);});
    reject([&]{stencilTarget(VK_SAMPLE_COUNT_8_BIT);});
    const auto invalidDestination=destination;destination.images[2]=destination.images[0];reject([&]{create({64,48});});destination=invalidDestination;
    destination.views[1]=VK_NULL_HANDLE;reject([&]{create({64,48});});destination=invalidDestination;
    reject([&]{SceneMultisampling target(backend,backend.allocator(),{64,48},VK_FORMAT_D32_SFLOAT,VK_FORMAT_R8G8B8A8_UNORM,SceneSecondaryResolve::Minimum,2,{destination},argv[1]);});
    check(backend.calls.empty(),"Attachment aliases, missing views and incompatible resolve policy reject before allocation");
    {
        auto target=create({64,48});check(target->byteSize()==64*48*64*2,"Budget counts HDR, depth and normal for both four-sample slots");
        check(target->allocatedByteSize()==backend.allocator().statistics().liveImageBytes,"Actual allocator statistics remain observable");
        check(backend.allocator().statistics().liveImages==6,"Each source slot owns three images");
        check(target->sourceImage(0,0)!=target->sourceImage(1,0)&&target->framebuffer(0)!=target->framebuffer(1),"In-flight sources are distinct");
        reject([&]{target->framebuffer(2);});reject([&]{target->sourceImage(0,3);});
        RenderGraph graph;auto sources=target->importSources(graph,1,"source");std::array<RenderGraph::ResourceId,3> outputs{};
        for(unsigned i=0;i<3;++i){rhi::ImageBarrierDesc b;b.image=destination.images[i];if(i==1)b.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;outputs[i]=graph.importImage("output",b);}
        reject([&]{target->schedule(graph,1,0,sources,outputs,"missing");});check(graph.passes().empty()&&graph.resources().size()==6,"Missing producer rejects atomically");
        auto producer=graph.addPass("scene");for(unsigned i=0;i<3;++i)graph.attachment(producer,sources[i],i==1?RenderGraphUsage::DepthAttachment:RenderGraphUsage::ColorAttachment,i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        auto wrong=outputs;wrong[2]=wrong[0];reject([&]{target->schedule(graph,1,0,sources,wrong,"alias");});check(graph.passes().size()==1,"Aliases reject atomically");
        target->schedule(graph,1,0,sources,outputs,"resolve");std::string error;check(graph.compile(error),error.c_str());
        rhi::NullCommandRecorder direct;
        reject([&]{target->recordResolve(direct,2,0);});reject([&]{target->recordResolve(direct,0,1);});
        check(direct.calls.empty(),"Invalid direct resolve slots reject before recording");
        target->recordResolve(direct,1,0);
        check(direct.calls.front().name=="beginRenderPass"&&direct.calls.back().name=="endRenderPass","Direct resolve owns its pass scope");
        check(std::count_if(direct.calls.begin(),direct.calls.end(),[](const auto& c){return c.name=="draw";})==1,"Direct resolve draws once");
        rhi::NullCommandRecorder commands;graph.execute(&commands);check(graph.passes().size()==2&&graph.executionOrder().back()==1,"Resolve follows all source writers");
    }
    check(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,"Target destruction releases allocations");
    {
        destination.images[3]=reinterpret_cast<VkImage>(106);destination.views[3]=reinterpret_cast<VkImageView>(107);
        auto target=create({64,48});check(target->hasDisplayMask(),"Display destination selects the optional source attachment");
        check(target->byteSize()==64*48*68*2,"Display samples count one additional byte per sample within the existing budget");
        check(backend.allocator().statistics().liveImages==8,"Each display-enabled source slot owns four images");
        check(target->sourceImage(0,3)!=VK_NULL_HANDLE,"Display source image is observable");
        reject([&]{target->sourceImage(0,4);});reject([&]{target->sourceView(0,4);});
        RenderGraph graph;auto sources=target->importSources(graph,0,"display");
        const auto sourceMask=target->importDisplayMaskSource(graph,0,"display");
        std::array<RenderGraph::ResourceId,3> outputs{};
        for(unsigned i=0;i<3;++i){rhi::ImageBarrierDesc b;b.image=destination.images[i];if(i==1)b.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;outputs[i]=graph.importImage("display-output",b);}
        rhi::ImageBarrierDesc maskState;maskState.image=destination.images[3];maskState.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        const auto targetMask=graph.importImage("display-output-mask",maskState);
        const auto producer=graph.addPass("display-scene");
        for(unsigned i=0;i<3;++i)graph.attachment(producer,sources[i],i==1?RenderGraphUsage::DepthAttachment:RenderGraphUsage::ColorAttachment,
            i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const std::array<RenderGraph::ResourceId,2> masks{sourceMask,targetMask};
        reject([&]{target->schedule(graph,0,0,sources,outputs,"missing-mask-producer",masks);});
        reject([&]{target->schedule(graph,0,0,sources,outputs,"missing-mask-contract");});
        check(graph.passes().size()==1,"Missing display dependencies reject before pass insertion");
        graph.attachment(producer,sourceMask,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        reject([&]{target->schedule(graph,0,0,sources,outputs,"aliased-mask",std::array<RenderGraph::ResourceId,2>{sourceMask,outputs[0]});});
        target->schedule(graph,0,0,sources,outputs,"display-resolve",masks);
        std::string error;check(graph.compile(error),error.c_str());rhi::NullCommandRecorder commands;graph.execute(&commands);
        check(graph.executionOrder().back()==1,"Display resolution follows all surface producers");
    }
    check(backend.allocator().statistics().liveImages==0,"Display source destruction releases every allocation");
    backend.supportedSamples|=VK_SAMPLE_COUNT_2_BIT;
    for(auto count:{VK_SAMPLE_COUNT_2_BIT,VK_SAMPLE_COUNT_4_BIT}){
        auto target=stencilTarget(count);
        check(target->samples()==count,"Source sample count");
        RenderGraph stencilGraph;
        auto sourceIds=target->importSources(stencilGraph,0,"stencil");
        check(stencilGraph.resources().at(sourceIds[1]).initial.aspectMask==
            (VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT),"Combined source barrier");
        check(target->byteSize()==64*48*21*2*static_cast<unsigned>(count),"Stencil and mask budget");
        check(target->sourceDescription()->attachments.at(1).clearStencil,"Stencil initialized in source pass");
        for(auto& attachment:target->sourceDescription()->attachments)
            check(attachment.samples==count,"Consistent attachment samples");
        for(unsigned i=0;i<2;++i)
            check(target->depthAttachmentView(i)&&target->depthAttachmentView(i)!=target->sourceView(i,1),
                "Separate attachment and sampled depth views");
    }
    check(backend.allocator().statistics().liveImages==0,"Stencil targets release images");
    const auto beforeInvalid=backend.calls.size();destination.views[3]=VK_NULL_HANDLE;
    reject([&]{create({64,48});});check(backend.calls.size()==beforeInvalid,"Partial display destinations reject before allocation");
    destination=invalidDestination;
    reject([&]{SceneMultisampling broken(backend,backend.allocator(),{64,48},VK_FORMAT_D32_SFLOAT,VK_FORMAT_R8G8B8A8_UNORM,SceneSecondaryResolve::Average,2,{destination},"missing-shaders");});
    check(backend.allocator().statistics().liveImages==0,"Shader load failure rolls back allocations");
    for (const auto samples : {VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT}) {
        auto mainTarget = stencilTarget(samples);
        const auto pair = mainTarget->snapshotAttachments();
        const auto before = backend.allocator().statistics().liveImageBytes;
        const auto depth = VK_FORMAT_D32_SFLOAT_S8_UINT;
        const auto makeSnapshot = [&](VkExtent2D size, VkFormat format, unsigned slots, VkSampleCountFlagBits count,
                                      const std::string& shaders, SceneMultisampleDestination output) {
            return std::make_unique<SceneMultisampling>(
                backend, backend.allocator(), size, format, VK_FORMAT_R32_SFLOAT, SceneSecondaryResolve::Minimum,
                slots, std::vector{output}, shaders, true, count, pair.lock());
        };
        const auto wrongCount = samples == VK_SAMPLE_COUNT_2_BIT ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_2_BIT;
        reject([&] { makeSnapshot({32,48}, depth, 2, samples, argv[1], destination); });
        reject([&] { makeSnapshot({64,48}, VK_FORMAT_D32_SFLOAT, 2, samples, argv[1], destination); });
        reject([&] { makeSnapshot({64,48}, depth, 1, samples, argv[1], destination); });
        reject([&] { makeSnapshot({64,48}, depth, 2, wrongCount, argv[1], destination); });
        auto alias = destination;
        alias.images[0] = mainTarget->sourceImage(1, 1);
        reject([&] { makeSnapshot({64,48}, depth, 2, samples, argv[1], alias); });
        reject([&] { makeSnapshot({64,48}, depth, 2, samples, "missing-shaders", destination); });
        check(backend.allocator().statistics().liveImageBytes == before && !pair.expired(),
              "Early rejection and partial construction preserve the primary images");
        auto snapshot = makeSnapshot({64,48}, depth, 2, samples, argv[1], destination);
        check(snapshot->reusesPrimaryAttachments() && !mainTarget->reusesPrimaryAttachments() &&
              snapshot->snapshotAttachments().expired() && snapshot->reusedByteSize() > 0 &&
              snapshot->allocatedByteSize() + before == backend.allocator().statistics().liveImageBytes,
              "Only the preceding snapshot can borrow, and accounting separates actual allocations");
        check(backend.allocator().statistics().liveImages == 8, "Only two private receiver images are added");
        for (unsigned slot = 0; slot < 2; ++slot) {
            for (unsigned i = 0; i < 2; ++i) {
                check(mainTarget->sourceImage(slot, i) == snapshot->sourceImage(slot, i) &&
                      mainTarget->sourceView(slot, i) != snapshot->sourceView(slot, i),
                      "Reuse images with independent views");
            }
            check(snapshot->sourceImage(slot, 2) != mainTarget->sourceImage(slot, 2), "Keep fog receiver samples alive");
            check(snapshot->depthAttachmentView(slot) != snapshot->sourceView(slot, 1),
                  "Shared stencil depth still has a separate sampled view");
            RenderGraph graph;
            const auto ids = mainTarget->importSources(graph, slot, "main");
            const std::array<RenderGraph::ResourceId, 2> shared{ids[0], ids[1]};
            reject([&] { snapshot->importSources(graph, slot, "no-ids"); });
            reject([&] { snapshot->importSources(graph, 1 - slot, "other-slot", shared); });
            reject([&] { mainTarget->importSources(graph, slot, "backwards", shared); });
            auto wrong = shared;
            wrong[1] = ids[2];
            reject([&] { snapshot->importSources(graph, slot, "wrong-aspect", wrong); });
            check(graph.resources().size() == 3, "Invalid reuse rejected before importing additional images");
            const auto reused = snapshot->importSources(graph, slot, "snapshot", shared);
            check(reused[0] == ids[0] && reused[1] == ids[1] && reused[2] != ids[2] &&
                  graph.resources().size() == 4, "Retain graph identity across writes");
            const auto producer = graph.addPass("first");
            graph.write(producer, ids[0]);
            reject([&] { snapshot->importSources(graph, slot, "late", shared); });
        }
        if (samples == VK_SAMPLE_COUNT_2_BIT) {
            snapshot.reset();
            check(backend.allocator().statistics().liveImageBytes == before, "Snapshot retired before primary");
            mainTarget.reset();
        } else {
            mainTarget.reset();
            check(!pair.expired() && backend.allocator().statistics().liveImages == 6,
                  "Primary retired before snapshot");
            snapshot.reset();
        }
        check(pair.expired() && backend.allocator().statistics().liveImages == 0, "Release shared images once");
        auto original = stencilTarget(samples);
        const auto pass = original->renderPass();
        const auto previous = original->sourcePassLease();
        const auto retired = original->snapshotAttachments();
        original.reset();
        check(retired.expired() && backend.allocator().statistics().liveImages == 0,
              "A pass lease retains no multisample images");
        SceneMultisampling resized(backend, backend.allocator(), {43, 29}, depth,
                                   VK_FORMAT_R8G8B8A8_UNORM, SceneSecondaryResolve::Average, 2,
                                   {destination}, argv[1], false, samples, {}, previous);
        check(resized.renderPass() == pass && resized.sourcePassLease() == previous &&
                  resized.byteSize() == 43 * 29 * 20 * 2 * samples &&
                  resized.depthAttachmentView(0) != resized.sourceView(0, 1),
              "A scale change retains the stencil pass, replaces both image slots and keeps a separate depth view");
        const auto baseline = backend.allocator().statistics().liveImageBytes;
        const auto cold = [&](rhi::NullRhi& driver, VkFormat depthFormat, VkFormat secondary,
                              VkSampleCountFlagBits count, SceneMultisampleDestination output) {
            SceneMultisampling replacement(driver, driver.allocator(), {27, 19}, depthFormat, secondary,
                                            SceneSecondaryResolve::Average, 2, {output}, argv[1], false,
                                            count, {}, previous);
            check(replacement.sourcePassLease() != previous, "Incompatible pass must be replaced");
        };
        cold(backend, depth, VK_FORMAT_R8G8B8A8_UNORM, wrongCount, destination);
        cold(backend, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, samples, destination);
        cold(backend, depth, VK_FORMAT_R32_SFLOAT, samples, destination);
        auto masked = destination;
        masked.images[3] = reinterpret_cast<VkImage>(160);
        masked.views[3] = reinterpret_cast<VkImageView>(161);
        cold(backend, depth, VK_FORMAT_R8G8B8A8_UNORM, samples, masked);
        rhi::NullRhi other;
        other.supportedSamples = backend.supportedSamples;
        cold(other, depth, VK_FORMAT_R8G8B8A8_UNORM, samples, destination);
        reject([&] {
            SceneMultisampling broken(backend, backend.allocator(), {43, 29}, depth,
                                       VK_FORMAT_R8G8B8A8_UNORM, SceneSecondaryResolve::Average,
                                       2, {destination}, "missing-shaders", false, samples, {}, previous);
        });
        check(resized.renderPass() == pass && backend.allocator().statistics().liveImageBytes == baseline &&
                  !other.allocator().statistics().liveImages,
              "A failed resize preserves the retained pass and releases only its own allocations");
    }
    check(backend.allocator().statistics().liveImages == 0, "Scaled views retire all attachments");
    std::cout<<"Scene multisampling ownership, bounded budget, source slots, graph validation and failure rollback passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
