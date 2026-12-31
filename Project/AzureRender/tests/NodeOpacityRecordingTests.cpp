#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "scenes/mesh/MeshGraphData.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <sstream>
#include <type_traits>
#include <nlohmann/json.hpp>

using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
class Capture final:public rhi::ICommandRecorder {
public:
    struct Draw {unsigned pass,first;std::array<float,16> transform;unsigned materialAndSelection=0;bool materialUpdated=false;unsigned instances=1,source=0;};
    std::vector<Draw> draws;
    std::array<unsigned char,212> constants{};
    unsigned pass=0;
    bool materialUpdated=false;
    unsigned indirectCalls=0;
    unsigned colorStreamBindings=0;
    std::vector<VkPipeline> boundPipelines;
    void beginRenderPass(const rhi::RenderPassBeginDesc&) override{++pass;}
    void endRenderPass() override{}
    void setViewport(float,float,float=0,float=0) override{}
    void setScissor(VkExtent2D,VkOffset2D={}) override{}
    void bindComputePipeline(VkPipeline) override{}
    void bindComputeDescriptorSet(VkPipelineLayout,VkDescriptorSet) override{}
    void bindPipeline(VkPipeline pipeline) override{boundPipelines.push_back(pipeline);}
    void bindGraphicsDescriptorSets(VkPipelineLayout pipelineLayout, const VkDescriptorSet* table,
                                    std::uint32_t count) override {
        if (count != 3 || !table || !table[0] || !table[1] || !table[2] || table[0] == table[1] ||
            table[0] == table[2] || table[1] == table[2])
            throw std::logic_error("Missing frame, material or feature descriptors");
        bindDescriptorSet(pipelineLayout, table[1]);
    }
    void bindDescriptorSet(VkPipelineLayout,VkDescriptorSet) override{}
    void pushConstants(VkPipelineLayout,VkShaderStageFlags,unsigned offset,const void* data,unsigned size) override {
        require(offset+size<=constants.size(),"Push constants exceed the shared range");
        std::memcpy(constants.data()+offset,data,size);
        if(offset<=124&&offset+size>=128)materialUpdated=true;
    }
    void bindVertexBuffer(VkBuffer,VkDeviceSize) override{}
    void bindVertexStream(std::uint32_t binding,VkBuffer buffer,VkDeviceSize offset) override {
        require(binding<rhi::kMaximumVertexBindings&&buffer!=VK_NULL_HANDLE,
            "Recorded vertex streams must have a valid binding and buffer");
        if(binding==0)bindVertexBuffer(buffer,offset);
        else {
            require(binding==1&&offset==0,"Material colors must use the full auxiliary stream");
            ++colorStreamBindings;
        }
    }
    void bindIndexBuffer(VkBuffer,VkDeviceSize) override{}
    void draw(unsigned) override{}
    void drawIndexed(unsigned,unsigned first,unsigned count=1,unsigned source=0) override {
        Draw draw{pass,first,{}};
        draw.instances=count;draw.source=source;
        std::memcpy(draw.transform.data(),constants.data()+144,sizeof(draw.transform));
        std::memcpy(&draw.materialAndSelection,constants.data()+124,sizeof(draw.materialAndSelection));
        draw.materialUpdated=materialUpdated;materialUpdated=false;
        draws.push_back(draw);
    }
    void drawIndexedIndirect(VkBuffer,VkDeviceSize,unsigned,unsigned) override{++indirectCalls;}
    void dispatch(unsigned,unsigned,unsigned) override{}
    void imageBarrier(const rhi::ImageBarrierDesc&) override{}
    void bufferBarrier(const rhi::BufferBarrierDesc&) override{}
    void clearColorImage(VkImage,VkImageLayout,const VkClearColorValue&) override{}
    void copyImageToBuffer(VkImage,VkBuffer,VkExtent2D) override{}
    void writeTimestamp(VkQueryPool,unsigned,VkPipelineStageFlagBits) override{}
};

void verify(const std::filesystem::path& shaders,bool bindless,bool compute,bool materialOrigin=false,bool rejectOriginBudget=false) {
    rhi::NullRhi backend;CharacterSceneRenderer renderer;RenderContext context;
    context.rhi=&backend;context.allocator=&backend.allocator();context.shaderDirectory=shaders.string();
    context.renderExtent={256,192};context.bindlessTextures=bindless;context.computeSkinning=compute;
    context.cullingEnabled=false;
    if(materialOrigin){context.gpuCulling=true;context.qaInstanceCount=3;}
    auto& limits=context.descriptorLimits;
    limits.maxImageDimension2D=4096;
    limits.maxPerStageDescriptorSamplers=limits.maxDescriptorSetSamplers=4096;
    limits.maxPerStageDescriptorSampledImages=limits.maxDescriptorSetSampledImages=4096;
    limits.maxPerStageResources=4096;
    if(rejectOriginBudget)limits.maxStorageBufferRange=5*sizeof(SceneInstanceGpuData);
    const auto source=std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    const auto path=(source/"assets_public/scene_inspector/assets/cube.gltf").generic_string();
    context.rampAtlasPath=(source/"assets_public/toon_ramp_atlas.ppm").string();
    auto asset=std::make_shared<LoadedAsset>(loadGltfAsset(path));
    asset->nodes[0].opacity=.5F;
    for(auto& material:asset->materials)material.materialFeatures|=MaterialFeatureSilhouetteOutline;
    auto& projected=asset->materials.at(0);
    projected.materialClass=AssetMaterialClass::Hair;
    projected.materialProfileVersion=2;
    projected.materialFeatures|=MaterialFeatureHairProjectedRamp|MaterialFeatureHairAnisotropy;
    projected.projectedHairRamp.present=true;
    projected.projectedHairRamp.parameterWidth=projected.projectedHairRamp.parameterHeight=2;
    projected.projectedHairRamp.parameterPixels={0,128,0,255, 0,128,0,255, 0,128,0,255, 0,128,0,255};
    projected.textureSettings[5].colorSpace=projected.textureSettings[7].colorSpace="linear";
    if(materialOrigin) {
        asset->nodes[0].opacity=1;
        for(auto& material:asset->materials) {
            material.materialClass=AssetMaterialClass::Skin;material.materialProfileVersion=2;
            material.materialFeatures=MaterialFeatureSilhouetteOutline|MaterialFeatureShadowColorLut|MaterialFeatureNprDiffuse;
            material.projectedHairRamp={};material.nprDiffuse.present=true;
            material.nprDiffuse.rimOrigin={true,0,asset->nodes[0].name};
            material.shadowColorLutWidth=4;material.shadowColorLutHeight=2;
            material.shadowColorLutPixels.assign(32,255);
        }
    }
    std::map<std::string,std::shared_ptr<const LoadedAsset>> prepared{{path,asset}};
    context.preparedMeshes=&prepared;
    context.scene.resources.push_back({"cube",path});
    scene::SceneNodeDesc node;node.id="cube";node.resourceId="cube";context.scene.nodes.push_back(node);
    RenderSettings settings;settings.faceSdfFeature=false;settings.showcasePlatformFeature=false;
    settings.morphWeights={.4F,.6F};context.renderSettings=&settings;
    if(rejectOriginBudget) {
        bool rejected=false;std::string reason;
        try{renderer.onLoad(context);}catch(const std::exception& error){rejected=true;reason=error.what();}
        renderer.onUnload(context);
        require(rejected&&reason.find("Material origin instances exceed the device storage range")!=std::string::npos,
            "Material origin storage must reject the device range before exposing oversized instance descriptors");
        require(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,
            "Rejected material origin budgets must release all partially loaded resources");
        return;
    }
    renderer.onLoad(context);
    require(std::any_of(backend.calls.begin(),backend.calls.end(),[](const auto& call) {
        return call.name=="writeDescriptorBuffer"&&call.detail.find(" binding=27")!=std::string::npos;
    }),"Both descriptor paths must bind the immutable projected hair material table");
    SceneFrameData frame;frame.renderSettings=&settings;frame.swapchainWidth=256;frame.swapchainHeight=192;
    frame.timeSeconds = 1.25;
    frame.gizmoActive=true;frame.selectedPrimitiveIndex=0;
    frame.gizmoTranslation[0]=.75F;frame.gizmoRotation[1]=30;frame.gizmoScale[0]=2;
    renderer.updateFrame(frame);
    Capture capture;context.commands=&capture;renderer.recordScene(context);
    require(capture.colorStreamBindings>0,"Material recording must bind its vertex color stream");
    unsigned selected=0,unselected=0,originBatches=0;
    for(const auto& draw:capture.draws) {
        if(materialOrigin&&draw.source==3&&draw.instances==3)++originBatches;
        if(!materialOrigin)require(draw.source==0,"Default material draws must preserve their physical instance slot");
        const auto primitive=std::find_if(asset->primitives.begin(),asset->primitives.end(),[&](const auto& value){return value.firstIndex==draw.first;});
        require(primitive!=asset->primitives.end(),"Recorded draw must address a fixture primitive");
        if(draw.materialUpdated)require((draw.materialAndSelection>>1U)==primitive->materialIndex,
            "Each surface material update must retain its stable table index");
        if(draw.first==asset->primitives[0].firstIndex) {
            ++selected;
            if(std::abs(draw.transform[12]-.75F)>.00001F) {
                std::cerr<<"Gizmo translation lost in pass "<<draw.pass<<'\n';
                throw std::runtime_error("Every consuming pass must use the selected primitive transform");
            }
            require(std::abs(draw.transform[0]-std::sqrt(3.F))<.00001F,
                "Every consuming pass must retain gizmo rotation and scale");
        } else if(draw.first==asset->primitives[1].firstIndex) {
            ++unselected;
            require(draw.transform[12]==0&&draw.transform[0]==1,
                "Other primitives must retain their identity gizmo transform");
        }
    }
    require(selected>=6&&unselected>=6,"Fixture must consume both primitives in shadow, mask, surface and outline");
    if(materialOrigin) {
        require(originBatches>=2,"Independent material origins must preserve three-instance surface batches and shared-node reuse");
        require(capture.indirectCalls==0,"Material origin batches must use the direct path with their own instance records");
    }
    // Submit the old graph after preparing a different slot. Its policy and
    // recording must be independent of debug overrides and future transforms.
    RenderGraph graph;
    SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                  graph.addResource("normal"), graph.addResource("shadow")};
    RenderGraphBlackboard board;
    renderer.registerViewPasses(graph, resources, context, board);
    std::string error;
    require(graph.compile(error), "Could not compile the frozen geometry graph");
    const auto& geometry = board.require(characterGeometry);
    static_assert(std::is_same_v<decltype(geometry.context), std::shared_ptr<const mesh::MeshRecording>>);
    static_assert(sizeof(mesh::MeshRecording) < sizeof(RenderContext) / 2);
    const auto& frozen = *geometry.instances;
    require(geometry.context && !board.find(RenderGraphKey<CharacterGeometryBindings>{"character.geometry"}),
            "The graph must publish the versioned mesh recording data only");
    frame.currentFrame = 1;
    frame.timeSeconds = 22;
    frame.gizmoTranslation[0] = -1.25F;
    frame.qaIsolationMode = 1;
    frame.qaEffectMode = 4;
    frame.qaEffectEnabled = false;
    renderer.updateFrame(frame);
    require(frozen.frameIndex == 0 && frozen.draw.width == 256 && frozen.draw.isolation == 0 &&
                frozen.draw.effect == 0 && frozen.draw.timeSeconds == 1.25F && frozen.gizmo.translation[0] == .75F,
            "A prepared slot must preserve its own raster choices and pose");
    Capture replay;
    context.commands = nullptr;
    context.renderSettings = nullptr;
    context.renderExtent = {1, 1};
    context.currentFrame = 1;
    require(geometry.context->currentFrame == 0 && geometry.context->renderExtent.width == 256 &&
                geometry.context->renderExtent.height == 192,
            "A recorded view must retain its original frame and render extent");
    graph.execute(&replay, {}, true);
    context.currentFrame = 0;
    context.renderExtent = {256, 192};
    context.renderSettings = &settings;
    require(replay.boundPipelines == capture.boundPipelines && capture.draws.size() == replay.draws.size() &&
                replay.indirectCalls == capture.indirectCalls,
            "Replaying a frame must preserve pass selection and indirect dispatches");
    for (std::size_t i = 0; i < replay.draws.size(); ++i) {
        const auto& a = capture.draws[i];
        const auto& b = replay.draws[i];
        require(a.pass == b.pass && a.first == b.first && a.transform == b.transform &&
                    a.materialAndSelection == b.materialAndSelection && a.source == b.source &&
                    a.instances == b.instances && a.materialUpdated == b.materialUpdated,
                "Prepared draw state changed after another slot was built");
    }
    renderer.onUnload(context);
    require(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,
        "Gizmo opacity fixture must release all renderer resources");
}
void verifyOverlayLifetime(const std::filesystem::path& shaders,bool inclusive,bool additive,bool colored,bool lit=false,bool write=false,bool surfaceOverlay=false) {
    rhi::NullRhi backend;CharacterSceneRenderer renderer;RenderContext context;
    context.rhi=&backend;context.allocator=&backend.allocator();context.shaderDirectory=shaders.string();
    context.renderExtent={128,128};context.cullingEnabled=false;
    const auto source=std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    const auto path=(source/"assets_public/scene_inspector/assets/cube.gltf").generic_string();
    context.rampAtlasPath=(source/"assets_public/toon_ramp_atlas.ppm").string();
    auto asset=std::make_shared<LoadedAsset>(loadGltfAsset(path));
    for(auto& material:asset->materials) {
        material.materialClass=AssetMaterialClass::Generic;material.materialProfileVersion=2;
        material.materialFeatures=MaterialFeatureUnlitSurface|MaterialFeatureUnlitTextureLayers;
        material.alphaMode=AssetAlphaMode::Blend;
        auto& layers=material.unlitTextureLayers;layers.present=true;layers.layerCount=1;
        layers.layers[0].texture=0;layers.softIntersectionEnabled=false;
        layers.depthCompare=inclusive?UnlitTextureLayers::DepthCompare::LessOrEqual:UnlitTextureLayers::DepthCompare::Less;
        layers.composite=additive?UnlitTextureLayers::Composite::Additive:UnlitTextureLayers::Composite::Alpha;
        layers.useVertexColor=colored;
        if(surfaceOverlay)layers.submission=UnlitTextureLayers::Submission::OpaqueOverlay;
        if(lit) {
            material.unlitTextureLayers={};material.materialClass=AssetMaterialClass::Fabric;
            material.materialFeatures=MaterialFeatureNeutralFallback;
            material.blendDepth.present=true;material.blendDepth.write=write;
            material.blendDepth.compare=inclusive?AssetMaterial::BlendDepth::Compare::LessOrEqual:AssetMaterial::BlendDepth::Compare::Less;
        }
    }
    if(colored)asset->vertexColors.assign(asset->vertices.size(),{1,1,1,1});
    std::map<std::string,std::shared_ptr<const LoadedAsset>> prepared{{path,asset}};
    context.preparedMeshes=&prepared;context.scene.resources.push_back({"overlay",path});
    scene::SceneNodeDesc node;node.id="overlay";node.resourceId="overlay";context.scene.nodes.push_back(node);
    RenderSettings settings;settings.faceSdfFeature=false;settings.showcasePlatformFeature=false;
    settings.characterPresentation.backgroundEnabled=false;context.renderSettings=&settings;
    renderer.onLoad(context);
    if(lit||surfaceOverlay) {
        SceneFrameData frame;frame.renderSettings=&settings;frame.swapchainWidth=128;frame.swapchainHeight=128;
        renderer.updateFrame(frame);Capture capture;context.commands=&capture;renderer.recordScene(context);
        bool selected=false;unsigned surfaceSelections=0;
        for(auto pipeline:capture.boundPipelines)for(const auto& call:backend.calls) {
            if(call.name!="createGraphicsPipeline"||call.detail.find("blend=1")==std::string::npos)continue;
            const auto handle=call.detail.substr(0,call.detail.find(' '));
            if(std::stoull(handle,nullptr,16)==reinterpret_cast<std::uintptr_t>(pipeline)) {
                require(call.detail.find(std::string("depth=1/")+(write?"1":"0"))!=std::string::npos,"Recorded blend pipeline preserves explicit depth writing");
                require(call.detail.find(std::string("compare=")+std::to_string(inclusive?VK_COMPARE_OP_LESS_OR_EQUAL:VK_COMPARE_OP_LESS)+" ")!=std::string::npos,"Recorded blend pipeline preserves explicit compare");
                if(surfaceOverlay){require(call.detail.find("masks=7/0/")!=std::string::npos,"Surface overlays preserve coverage and non-color attachments");++surfaceSelections;}
                selected=true;
            }
        }
        require(selected,"Explicit blend depth reaches actual surface recording");
        if(surfaceOverlay) {
            require(capture.draws.size()==asset->primitives.size()*2,"Surface overlays leave shadow depth ownership with the underlying surface");
            std::ostringstream fields;renderer.appendCaptureManifestFields(fields);
            const auto manifest=nlohmann::json::parse("{"+fields.str()+"\"fixture\":true}");
            require(manifest.at("transparentTriangles")==0,"Opaque overlays are excluded from transparent triangle work");
            require(surfaceSelections==asset->primitives.size()*2,"Surface overlays draw exactly once in snapshot and main color");
            for(const auto& draw:capture.draws)require(std::any_of(asset->primitives.begin(),asset->primitives.end(),[&](const auto& p){return p.firstIndex==draw.first;}),"Surface overlays retain original index ordering");
        }
        context.commands=nullptr;
    }
    renderer.onSwapchainRecreate(context);renderer.onUnload(context);
    std::set<std::string> pipelines;
    for(const auto& call:backend.calls) {
        const auto handle=call.detail.substr(0,call.detail.find(' '));
        if(call.name=="createGraphicsPipeline"||call.name=="createComputePipeline")
            require(pipelines.insert(handle).second,"Pipeline handles have one owner");
        if(call.name=="destroyPipeline"&&handle!="0x0")
            require(pipelines.erase(handle)==1,"Each pipeline is destroyed once");
    }
    require(pipelines.empty(),"Surface pipeline recreation and unload release every depth variant");
    require(backend.allocator().statistics().liveImages==0&&backend.allocator().statistics().liveBuffers==0,
        "Overlay recreation releases buffers and images");
}
}
int main(int argc,char** argv){try {
    require(argc==2,"Expected compiled shader directory");
    for(bool bindless:{false,true})for(bool compute:{false,true})for(bool origin:{false,true})verify(argv[1],bindless,compute,origin);
    verify(argv[1],false,false,true,true);
    for(bool inclusive:{false,true})for(bool additive:{false,true})for(bool colored:{false,true})
        verifyOverlayLifetime(argv[1],inclusive,additive,colored);
    for(bool inclusive:{false,true})for(bool write:{false,true})
        verifyOverlayLifetime(argv[1],inclusive,false,false,true,write);
    for(bool colored:{false,true})verifyOverlayLifetime(argv[1],true,true,colored,false,false,true);
    std::cout<<"Node opacity consuming passes share selected primitive transforms\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
