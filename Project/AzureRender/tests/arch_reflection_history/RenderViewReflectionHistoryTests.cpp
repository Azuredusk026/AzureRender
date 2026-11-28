#include "render/RenderViewService.hpp"
#include "render/RenderGraphBlackboard.hpp"
#include "render/TransientResourcePool.hpp"
#include "rhi/NullRhi.hpp"
#include "scenes/CharacterSceneRenderer.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace azurerender;

namespace {
void require(bool condition,const char* reason) {
    if(!condition) throw std::runtime_error(reason);
}

nlohmann::json diagnostics(const CharacterSceneRenderer& renderer) {
    std::ostringstream output;
    output<<'{';
    renderer.appendCaptureManifestFields(output);
    output<<"\"acceptance\":true}";
    return nlohmann::json::parse(output.str());
}

void history(const CharacterSceneRenderer& renderer, std::uint64_t input) {
    const auto data=diagnostics(renderer);
    require(data.at("screenReflectionComputeActive").get<bool>(),"The native reflection pass did not record");
    require(data.at("screenReflectionTemporalPrepared").get<bool>(),"The native history resources are unavailable");
    require(data.at("screenReflectionHistoryValid").get<bool>()==(input!=0),"Unexpected reflection history validity");
    if(data.at("screenReflectionHistoryInputSubmission").get<std::uint64_t>()!=input)
        throw std::runtime_error("Reflection selected the wrong view history: "+data.at("screenReflectionHistoryInputSubmission").dump());
}

struct GraphHistory {
    VkImage opaque{}, previousOpaque{}, filtered{};
    std::array<VkImageView,2> raw{}, previous{}, output{};
};

void readLinearBindings(const rhi::NullRhi& backend,std::size_t start,GraphHistory& capture) {
    struct Set {
        std::array<VkImageView,8> views{};
        unsigned sampled=0,storage=0;
    };
    std::map<VkDescriptorSet,Set> writes;
    for(std::size_t i=start;i<backend.descriptorImageWrites.size();++i) {
        const auto& write=backend.descriptorImageWrites[i];
        if(write.binding>=8) continue;
        auto& set=writes[write.set];
        set.views[write.binding]=write.view;
        if(write.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) set.sampled|=1U<<write.binding;
        if(write.type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) set.storage|=1U<<write.binding;
    }
    unsigned matches=0;
    for(const auto& [_,set]:writes) {
        if(set.sampled!=0x3f || set.storage!=0xc0) continue;
        capture.raw={set.views[0],set.views[1]};
        capture.previous={set.views[2],set.views[3]};
        capture.output={set.views[6],set.views[7]};
        ++matches;
    }
    require(matches==1,"Expected one native linear temporal descriptor set per view");
}

void fixture(const std::filesystem::path& shaders,const std::filesystem::path& assets,
             ScreenSpaceReflectionAlgorithm algorithm,bool declaredRoots) {
    rhi::NullRhi backend;
    TransientResourcePool pool(backend.allocator());
    rhi::NullCommandRecorder recorder;
    RenderContext context;
    context.rhi=&backend;
    context.allocator=&backend.allocator();
    context.device=reinterpret_cast<VkDevice>(1);
    context.commands=&recorder;
    context.shaderDirectory=shaders.generic_string();
    context.rampAtlasPath=(assets/"assets_public/toon_ramp_atlas.ppm").generic_string();
    context.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat=context.shadowFormat=VK_FORMAT_D32_SFLOAT;
    context.normalFormat=VK_FORMAT_R8G8B8A8_UNORM;
    context.bindlessTextures=false;
    context.computeShaders=true;
    context.cullingEnabled=false;
    context.shadowMapSize=64;
    auto& limits=context.descriptorLimits;
    limits.maxImageDimension2D=4096;
    limits.maxPerStageDescriptorSamplers=limits.maxDescriptorSetSamplers=4096;
    limits.maxPerStageDescriptorSampledImages=limits.maxDescriptorSetSampledImages=4096;
    limits.maxPerStageResources=4096;

    std::vector<CharacterSceneRenderer*> renderers;
    RenderViewService views(context,[&](const std::string& name) {
        require(name=="character","The existing character scene renderer is required");
        auto renderer=std::make_unique<CharacterSceneRenderer>();
        renderers.push_back(renderer.get());
        return renderer;
    },[]{},2);
    RenderViewDescriptor left;
    left.rendererId="character";
    left.extent={128,96};
    left.settings.antiAliasing=3;
    left.settings.sceneLightingEnabled=true;
    left.settings.faceSdfFeature=false;
    left.settings.showcasePlatformFeature=false;
    left.settings.screenSpaceReflection.enabled=true;
    left.settings.screenSpaceReflection.algorithm=algorithm;
    const auto path=(assets/"assets_public/scene_inspector/assets/cube.gltf").generic_string();
    left.scene.resources.push_back({"cube",path});
    scene::SceneNodeDesc node;
    node.id="scene-cube";
    node.resourceId="cube";
    left.scene.nodes.push_back(node);
    auto right=left;
    right.cameraPosition={-2,2,5};
    const auto original=views.create(left);
    auto a=original;
    const auto b=views.create(right);
    auto* aRenderer=renderers.at(0);
    auto* bRenderer=renderers.at(1);
    constexpr RenderGraphKey<RenderViewSample> outputKey{"reflection-acceptance.view-output"};
    std::array<GraphHistory,2> committed{};
    const bool linear=algorithm==ScreenSpaceReflectionAlgorithm::Linear;

    auto frame=[&](std::uint64_t submission,unsigned slot,bool wantA,bool wantB,
                   bool producesA,bool producesB,bool accept,std::uint64_t previousA,std::uint64_t previousB) {
        context.currentFrame=slot;
        recorder.calls.clear();
        if(wantA) views.request(a);
        if(wantB) views.request(b);
        RenderGraph graph;
        views.schedule(graph,SceneFrameData{},context,submission);
        RenderGraphBlackboard aBoard,bBoard;
        const auto attach=[&](RenderViewHandle handle,RenderGraphBlackboard& board) {
            if(auto sample=views.sampleForGraph(handle,graph,submission)) board.publish(outputKey,*sample);
        };
        if(wantA) attach(a,aBoard);
        if(wantB) attach(b,bBoard);
        const auto* aImage=aBoard.find(outputKey);
        const auto* bImage=bBoard.find(outputKey);
        require(bool(aImage)==producesA&&bool(bImage)==producesB,"Unexpected view output publication");
        if(aImage&&bImage) require(aImage->view!=bImage->view&&aImage->resource!=bImage->resource,
                                    "Two view blackboards expose an aliased graph output");
        const auto consumer=graph.addPass("existing-reflection-view-consumer");
        for(const auto* image:{aImage,bImage})
            if(image) graph.use(consumer,image->resource,RenderGraphUsage::Sampled,false);
        auto resolved=RenderGraph::ResourceId{UINT32_MAX};
        auto discarded=RenderGraph::ResourceId{UINT32_MAX};
        bool recordedDiscarded=false;
        if(declaredRoots) {
            resolved=graph.createTransientBuffer("view-acceptance-output",64,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            graph.use(consumer,resolved,RenderGraphUsage::Storage,true);
            graph.markOutput(resolved);
            // The existing view service registers its completion callback as the view owner pass.
            for(RenderGraph::PassId id=0;id<consumer;++id)
                if(graph.passes().at(id).name.rfind("view-owner-",0)==0) graph.markSideEffect(id);
            discarded=graph.createTransientBuffer("unconsumed-view-scratch",128,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            graph.use(graph.addPass("unconsumed-view-pass",[&]{recordedDiscarded=true;}),
                      discarded,RenderGraphUsage::Storage,true);
        }
        std::string error;
        if(!graph.compile(error)) throw std::runtime_error(error);
        if(declaredRoots) {
            graph.realizeResources(pool,submission);
            require(graph.buffer(resolved)!=VK_NULL_HANDLE&&graph.buffer(discarded)==VK_NULL_HANDLE,
                    "Execution roots must realize only referenced transient buffers");
            pool.retireFrame(submission-1);
            pool.trim();
            require(pool.liveCount()==1,"Incomplete view output lease retired early");
        }
        require(!views.submitted(submission)||(!producesA&&!producesB),"Unrecorded views cannot publish history");
        std::array<GraphHistory,2> recorded{};
        std::size_t descriptorStart=0;
        unsigned index=producesA?0:1;
        graph.execute(&recorder,{},false,[&](RenderGraph::PassId passId,bool begin) {
            const auto& pass=graph.passes().at(passId);
            if(pass.name!="character-compute-reflection") return;
            if(begin) {
                descriptorStart=backend.descriptorImageWrites.size();
                return;
            }
            auto& capture=recorded.at(index++);
            for(const auto& use:pass.uses) {
                const auto& resource=graph.resources().at(use.resource);
                if(resource.name==kCameraOpaqueColorResource) capture.opaque=resource.initial.image;
                if(resource.name=="character-reflection-previous-color") capture.previousOpaque=resource.initial.image;
            }
            for(const auto id:pass.writes) {
                const auto& resource=graph.resources().at(id);
                if(resource.name=="character-filtered-reflection") capture.filtered=resource.initial.image;
            }
            if(linear) readLinearBindings(backend,descriptorStart,capture);
            require(capture.opaque&&capture.filtered,"Reflection must retain its declared graph input and output");
        });
        require(index==(producesB?2U:1U),"Wrong number of native reflection passes");
        require(!recordedDiscarded,"An unreferenced output survived execution root pruning");
        const std::array<bool,2> active{producesA,producesB};
        const std::array<std::uint64_t,2> previous{previousA,previousB};
        if(producesA&&producesB) {
            require(recorded[0].opaque!=recorded[1].opaque&&recorded[0].filtered!=recorded[1].filtered,
                    "Reflection graph attachments alias across views");
            if(linear) require(recorded[0].output[0]!=recorded[1].output[0]&&recorded[0].output[1]!=recorded[1].output[1],
                               "Linear history attachments alias across views");
        }
        for(unsigned i=0;i<2;++i) {
            if(!active[i]) continue;
            if(linear) require(recorded[i].previous==(previous[i]?committed[i].output:recorded[i].raw),
                               "Linear reflection sampled history outside its own committed view");
            else require(recorded[i].previousOpaque==(previous[i]?committed[i].opaque:VK_NULL_HANDLE),
                         "Projected reflection sampled history outside its own committed view");
        }
        if(producesA) {
            aRenderer=renderers.size()>2?renderers.back():renderers[0];
            history(*aRenderer,previousA);
        }
        if(producesB) history(*bRenderer,previousB);
        require(accept?views.submitted(submission):views.cancel(submission),"View notification was rejected");
        if(accept) {
            for(unsigned i=0;i<2;++i) if(active[i]) committed[i]=recorded[i];
            views.complete(submission);
        }
        if(declaredRoots) {
            // Abandoned recording and a signaled submission both permit retirement in the NullRhi fixture.
            pool.retireFrame(submission);
            pool.trim();
            require(pool.liveCount()==0,"Completed view output lease failed to retire");
        }
    };

    frame(1,0,true,true,true,true,true,0,0);
    views.setCamera(a,{2.08F,1,3},{0,0,0});
    frame(2,1,true,true,true,true,true,1,1);
    frame(3,0,true,false,true,false,false,2,0);
    require(diagnostics(*aRenderer).at("screenReflectionHistorySubmission")==2,
            "Canceled view replaced its committed reflection source");
    frame(4,0,true,true,true,true,true,2,2);

    require(views.sample(a,5)!=VK_NULL_HANDLE,"A submitted result must be sampleable");
    views.resize(a,{160,104});
    frame(5,1,true,true,false,true,true,0,4);
    frame(6,0,true,true,true,true,true,0,5);
    require(views.describe(a).at("extent")==nlohmann::json({160,104}),"The resized view has the wrong extent");

    views.release(a);
    a=views.create(left);
    require(a!=original,"Reopened view reused the previous generation token");
    frame(7,1,true,true,true,true,true,0,6);
    CameraViewDescriptor camera;
    camera.position=right.cameraPosition;
    camera.target=right.cameraTarget;
    camera.fov=.80F;
    views.setCamera(b,camera);
    frame(8,0,false,true,false,true,true,0,0);
    require(diagnostics(*aRenderer).at("screenReflectionHistorySubmission")==7,
            "A projection change affected the other view's history");
    frame(9,1,false,true,false,true,true,0,8);
    frame(10,0,true,false,true,false,true,7,0);
    views.release(a);
    views.release(b);
    views.complete(10);
    require(backend.allocator().statistics().liveBuffers==0&&backend.allocator().statistics().liveImages==0,
            "Retired view resources leaked");
    std::cout<<(algorithm==ScreenSpaceReflectionAlgorithm::Linear?"linear":"projected")
        <<(declaredRoots?" rooted":" unrooted")
        <<": 10 graphs (9 accepted and 1 canceled), skipped global submissions, alternate slots, canceled recording, in-flight resize, reopen, projection cut, no live resources\n";
}
}

int main(int argc,char** argv) try {
    require(argc==3,"Expected the shader directory and existing asset root");
    for(const auto algorithm:{ScreenSpaceReflectionAlgorithm::Linear,ScreenSpaceReflectionAlgorithm::Projected})
        for(bool declaredRoots:{false,true}) fixture(argv[1],argv[2],algorithm,declaredRoots);
    return 0;
} catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
