#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"
#include "rhi/NullRhi.hpp"
#include <iostream>
#include <map>
#include <set>
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void verify(const char* shaders,bool indexed,AssetAlphaMode mode,unsigned features,float opacity,bool multisample,bool screenNormal=false){
    rhi::NullRhi backend;backend.supportedSamples=VK_SAMPLE_COUNT_1_BIT|VK_SAMPLE_COUNT_4_BIT;backend.sampleShadingSupported=true;
    CharacterSceneRenderer renderer;RenderContext context;context.rhi=&backend;context.allocator=&backend.allocator();
    context.shaderDirectory=shaders;context.renderExtent={128,96};context.bindlessTextures=indexed;context.cullingEnabled=false;
    context.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;context.depthFormat=VK_FORMAT_D32_SFLOAT;
    if(multisample)context.rasterizationSamples=VK_SAMPLE_COUNT_4_BIT;
    auto& limits=context.descriptorLimits;limits.maxImageDimension2D=4096;limits.maxPerStageResources=4096;
    limits.maxPerStageDescriptorSamplers=limits.maxDescriptorSetSamplers=4096;
    limits.maxPerStageDescriptorSampledImages=limits.maxDescriptorSetSampledImages=4096;
    const std::string root=AZURERENDER_TEST_SOURCE_DIR,path=root+"/assets_public/scene_inspector/assets/cube.gltf";
    context.rampAtlasPath=root+"/assets_public/toon_ramp_atlas.ppm";
    auto asset=std::make_shared<LoadedAsset>(loadGltfAsset(path));
    for(auto& node:asset->nodes)node.opacity=opacity;
    for(auto& material:asset->materials){material.alphaMode=mode;material.materialFeatures=features;material.materialClass=AssetMaterialClass::Skin;
        material.nprDiffuse.screenLightingNormal=screenNormal;
        if(screenNormal){material.materialProfileVersion=2;material.nprDiffuse.present=true;material.materialFeatures|=MaterialFeatureNprDiffuse;}}
    std::map<std::string,std::shared_ptr<const LoadedAsset>> meshes{{path,asset}};context.preparedMeshes=&meshes;
    context.scene.resources.push_back({"mesh",path});scene::SceneNodeDesc node;node.id="object";node.resourceId="mesh";context.scene.nodes.push_back(node);
    RenderSettings settings;settings.faceSdfFeature=false;settings.showcasePlatformFeature=false;
    settings.screenSpaceReflection.enabled=true;settings.sceneLightingEnabled=true;context.renderSettings=&settings;
    renderer.onLoad(context);SceneFrameData frame;frame.renderSettings=&settings;frame.swapchainWidth=128;frame.swapchainHeight=96;
    std::set<std::string> allCovered,allEarlyModules;
    for(unsigned generation=0;generation<2;++generation){
        if(generation)renderer.onSwapchainRecreate(context);
        renderer.updateFrame(frame);RenderGraph graph;
        SceneGraphResources resources{graph.addResource("color"),graph.addResource("depth"),graph.addResource("normal"),graph.addResource("shadow")};
        renderer.registerPasses(graph,resources,context);std::string error;require(graph.compile(error),error.c_str());
        std::set<std::string> prefill,covered,ordinaryCovered,earlyModules;
        for(const auto& call:backend.calls)if(call.name=="createShaderModule"&&call.detail.find(" earlyFragmentTests=1")!=std::string::npos)
            earlyModules.insert(call.detail.substr(0,call.detail.find(' ')));
        allEarlyModules.insert(earlyModules.begin(),earlyModules.end());
        for(const auto& call:backend.calls)if(call.name=="createGraphicsPipeline"){
            const auto at=call.detail.find(" fragmentModule=");if(at==std::string::npos)continue;
            const auto first=at+16;const auto module=call.detail.substr(first,call.detail.find(' ',first)-first);
            if(!earlyModules.count(module))continue;
            if(call.detail.find("fragmentSpec=1:"+std::to_string(unsigned(AssetMaterialClass::Skin))+"/")==std::string::npos)continue;
            const auto handle=call.detail.substr(0,call.detail.find(' '));ordinaryCovered.insert(handle);allCovered.insert(handle);
        }
        const bool ordinary=mode==AssetAlphaMode::Opaque&&!screenNormal;
        require(ordinaryCovered.size()==(!multisample&&ordinary?4*(generation+1):0),"Covered material-class pipelines require the loaded material's facing pair");
        for(const auto& call:backend.calls)if(call.name=="createGraphicsPipeline"&&call.detail.find("depthBias=1.000000/0.000000")!=std::string::npos&&call.detail.find(" masks=0/0/")!=std::string::npos){
            const auto handle=call.detail.substr(0,call.detail.find(' '));prefill.insert(handle);
            if(call.detail.find("fragment=0")!=std::string::npos){covered.insert(handle);allCovered.insert(handle);}
        }
        require(covered.size()==(multisample?0:6*(generation+1)),"Each generation must own six single-sample covered pipelines");
        unsigned checked=0;
        for(const auto& pass:graph.passes())if(pass.name=="character-opaque-depth"||pass.name=="character-main"){
            rhi::NullCommandRecorder commands;pass.recordCommands(commands);std::string current;unsigned draws=0,coveredColors=0;
            for(const auto& call:commands.calls){
                if(call.name=="bindPipeline")current=call.detail;
                if(call.name=="drawIndexed"&&prefill.count(current)){
                    ++draws;require((covered.count(current)!=0)==(!multisample&&opacity==1.F),"Covered pipeline must preserve fade and MSAA fallback");
                }
                if(call.name=="drawIndexed"&&ordinaryCovered.count(current))++coveredColors;
            }
            require((draws>0)==(mode==AssetAlphaMode::Opaque&&opacity>0&&(!screenNormal||pass.name=="character-main")),"Both workflows must preserve opaque-only prefill submission");++checked;
            require((coveredColors>0)==(!multisample&&ordinary&&opacity==1.F),"Both color workflows must select class early-depth only for full coverage");
        }
        require(checked==2,"Snapshot and main workflows must both execute");
    }
    renderer.onUnload(context);std::map<std::string,unsigned> destroyed;
    for(const auto& call:backend.calls)if(call.name=="destroyPipeline")++destroyed[call.detail];
    for(const auto& handle:allCovered)require(destroyed[handle]==1,"Covered pipeline must release exactly once across recreation and unload");
    std::map<std::string,unsigned> destroyedModules;
    for(const auto& call:backend.calls)if(call.name=="destroyShaderModule")++destroyedModules[call.detail];
    for(const auto& handle:allEarlyModules)require(destroyedModules[handle]==1,"Early-depth program ownership must release exactly once");
    require(!backend.allocator().statistics().liveImages&&!backend.allocator().statistics().liveBuffers,"All scene resources must release");
}
}
int main(int argc,char** argv)try{
    require(argc==2,"Expected shader directory");
    for(bool indexed:{false,true}){
        verify(argv[1],indexed,AssetAlphaMode::Opaque,0,1,false);
        verify(argv[1],indexed,AssetAlphaMode::Opaque,0,.5F,false);
        verify(argv[1],indexed,AssetAlphaMode::Opaque,0,0,false);
        verify(argv[1],indexed,AssetAlphaMode::Mask,0,1,false);
        verify(argv[1],indexed,AssetAlphaMode::Blend,0,1,false);
        verify(argv[1],indexed,AssetAlphaMode::Opaque,MaterialFeatureSqrtAlphaShadow,1,false);
        verify(argv[1],indexed,AssetAlphaMode::Mask,MaterialFeatureGeometryShadow,1,false);
        verify(argv[1],indexed,AssetAlphaMode::Opaque,0,1,true);
        verify(argv[1],indexed,AssetAlphaMode::Opaque,0,1,false,true);
    }
    std::cout<<"Material class early depth: two workflows, descriptors, opacity, screen normals, alpha modes, MSAA and ownership passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
