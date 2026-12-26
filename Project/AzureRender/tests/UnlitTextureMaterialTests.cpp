#include "assets/GltfLoader.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/MaterialData.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "render/DeformedBounds.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <chrono>
#include <stb_image_write.h>

using namespace azurerender;
using Json=nlohmann::json;
namespace {
unsigned checks=0;
void require(bool condition,const char* message){++checks;if(!condition)throw std::runtime_error(message);}
Json surface() {
 auto layer=[](const char* role,int texture){return Json{{"role",role},{"texture",texture},{"sampleMode","rgba"},
  {"uv",{{"set",0},{"scaleOffset",{1,1,0,0}},{"rotation",{1,0,0,1}},{"speed",{0,.1}}}}};};
 return {{"schemaVersion",2},{"lighting","unlit"},{"layers",Json::array({layer("base",0),layer("mask",1)})},
  {"tint",{1.3,1.3,1.3,1}},{"blendTint",{0,0,0,0}},{"clock",{{"rate",1},{"offsetSeconds",0}}},
  {"softIntersection",{{"distance",1.5},{"bias",0}}},{"highlightExpansion",{{"threshold",1},{"gain",3}}},
  {"postExposureWeight",1},{"globalColorWeight",1}};
}
}
int main(int argc,char** argv){try{
 require(argc==2,"Fixture path required");const auto original=std::filesystem::absolute(argv[1]);Json source;std::ifstream(original)>>source;
 for(const char* section:{"buffers","images"})for(auto& entry:source[section])if(entry.contains("uri")) {
  const auto uri=entry["uri"].get<std::string>();if(uri.rfind("data:",0)!=0)entry["uri"]=(original.parent_path()/uri).generic_string();
 }
 const auto folder=std::filesystem::temp_directory_path()/("azure-unlit-material-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));std::filesystem::create_directory(folder);
 struct Cleanup{std::filesystem::path p;~Cleanup(){std::error_code e;std::filesystem::remove_all(p,e);}}cleanup{folder};const auto path=folder/"fixture.gltf";
 unsigned bufferIndex=0;
 for(auto& entry:source["buffers"])if(entry.contains("uri")) {
  const auto uri=entry["uri"].get<std::string>();if(uri.rfind("data:",0)==0)continue;
  const auto name="geometry-"+std::to_string(bufferIndex++)+".bin";std::filesystem::copy_file(uri,folder/name);entry["uri"]=name;
 }
 const unsigned char basePixels[]={255,64,128,192, 32,192,64,128, 64,128,255,64, 192,255,32,255};
 const unsigned char maskPixels[]={64,192,128,160, 128,64,192,96, 192,128,64,224, 255,32,128,192};
 require(stbi_write_png((folder/"base.png").string().c_str(),2,2,4,basePixels,8)!=0,"Base PNG fixture");
 require(stbi_write_png((folder/"mask.png").string().c_str(),2,2,4,maskPixels,8)!=0,"Mask PNG fixture");
 source["images"]=Json::array({{{"uri","base.png"}},{{"uri","mask.png"}}});
 source["textures"]=Json::array({{{"source",0}},{{"source",1}}});
 source["materials"]=Json::array({{{"name","PublicSignalLayers"},{"alphaMode","BLEND"},{"doubleSided",true},
  {"extras",{{"azureRenderMaterial",{{"schemaVersion",2},{"class","generic"},{"features",{"unlit-surface","unlit-texture-layers"}},{"surface",surface()}}}}}}});
 for(auto& mesh:source["meshes"])for(auto& p:mesh["primitives"])p["material"]=0;
 source["samplers"]=Json::array({{{"wrapS",10497},{"wrapT",10497},{"minFilter",9729},{"magFilter",9729}},
  {{"wrapS",33071},{"wrapT",10497},{"minFilter",9985},{"magFilter",9729}}});
 source["textures"][0]["sampler"]=0;source["textures"][1]["sampler"]=1;
 const auto load=[&](const Json& doc){std::ofstream(path)<<doc.dump();return loadGltfAsset(path.string());};
 const auto reject=[&](const Json& doc){bool failed=false;try{(void)load(doc);}catch(const std::exception& e){failed=std::string(e.what()).find("unlit")!=std::string::npos;}require(failed,"Invalid graph must identify unlit ownership");};
 const auto asset=load(source);const auto& m=asset.materials.at(0);
 LoadedAsset analytic;
 {
  auto band=source;
  auto& layers=band["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["layers"];
  layers[0]={{"role","base"},{"sampleMode","noise-band"},{"heights",{5,12}},{"lowerColor",{1,2,3}},
    {"upperColor",{.5,.75,1}},{"phaseSpeeds",{1.5,2.25,3}},{"peak",.4},{"contrast",.3},{"frequency",2},
    {"cellDensity",.5},{"displacement",.75},{"reflectZ",true}};
  const auto masked=load(band);
  const auto& material=masked.materials.at(0);
  const auto constants=MaterialPushConstants(material,2);
  const auto packed=packMaterialSurfaceProfile(material);
  require(material.unlitTextureLayers.noiseBand&&material.unlitTextureLayers.layerCount==2
      &&packed.rows[9][2]==1.F&&packed.rows[16][2]==2.F,"Analytic base composes with the original image mask");
  require(packed.rows[17][0]==5.F&&packed.rows[17][1]==12.F&&packed.rows[18][2]==3.F
      &&packed.rows[18][3]==2.F&&packed.rows[19][0]==.5F&&packed.rows[19][3]==1.F
      &&packed.rows[20][3]==-1.F&&constants.styleParameters[0]==.75F
      &&constants.featureParameters==packed.rows[20],"Displacement and fragment fields share orientation and speed");
  require(materialWorldDisplacementMargin(masked)==1.5F&&materialWorldDisplacementMargin(asset)==0.F,
      "Culling bounds include world-space displacement independent of object scale");
  layers.erase(layers.begin()+1);
  band.erase("images");band.erase("textures");band.erase("samplers");
  analytic=load(band);
  require(analytic.materials.at(0).unlitTextureLayers.noiseBand.has_value(),"Image-free procedural surface import");
  auto saved=MaterialData::defaults("azure.profile");
  saved.surface={{"asset",{{"version","2.0"}}},{"materials",band["materials"]},{"textures",Json::array()}};
  const auto savedPath=folder/"procedural.azurematerial";
  std::ofstream(savedPath)<<saved.encode().dump();
  const auto reopened=MaterialData::load(savedPath);
  const auto standalone=reopened.interpret([](const std::string&)->std::filesystem::path {
      throw std::runtime_error("An analytic source must not request a texture");
  });
  require(reopened.encode()==saved.encode()&&reopened.textures.empty()
      &&packMaterialSurfaceProfile(standalone).rows==packMaterialSurfaceProfile(analytic.materials.at(0)).rows
      &&MaterialPushConstants(standalone,2).styleParameters==constants.styleParameters,
      "An image-free material round-trips its shape, displacement and clock");
  auto conflict=source;
  conflict["materials"][0]=band["materials"][0];
  conflict["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"]={{"index",0}};
  reject(conflict);
 }
 auto litSource=source;
 auto& litProfile=litSource["materials"][0]["extras"]["azureRenderMaterial"];
 litProfile={{"schemaVersion",2},{"class","fabric"},{"features",Json::array()},
  {"blendDepth",{{"schemaVersion",1},{"write",true},{"compare","less-or-equal"}}}};
 require(load(litSource).materials.at(0).blendDepth.write,"Lit transparent material retains explicit depth writing");
 for(const Json invalid:{Json(true),Json{{"schemaVersion",1},{"write",1}},
     Json{{"schemaVersion",1},{"compare","always"}},Json{{"schemaVersion",true}},
     Json{{"schemaVersion",1},{"unknown",false}}}) {
  auto bad=litSource;bad["materials"][0]["extras"]["azureRenderMaterial"]["blendDepth"]=invalid;
  bool failed=false;try{(void)load(bad);}catch(const std::exception& e){failed=std::string(e.what()).find("blendDepth")!=std::string::npos;}
  require(failed,"Invalid blend depth fields are rejected with ownership");
 }
 for(const char* mode:{"OPAQUE","MASK"}) {
  auto bad=litSource;bad["materials"][0]["alphaMode"]=mode;
  bool failed=false;try{(void)load(bad);}catch(const std::exception& e){failed=std::string(e.what()).find("blendDepth")!=std::string::npos;}
  require(failed,"Blend depth requires transparent material ownership");
 }
 auto unlitDepth=source;unlitDepth["materials"][0]["extras"]["azureRenderMaterial"]["blendDepth"]=litProfile["blendDepth"];
 bool unlitRejected=false;try{(void)load(unlitDepth);}catch(const std::exception& e){unlitRejected=std::string(e.what()).find("blendDepth")!=std::string::npos;}
 require(unlitRejected,"Layered unlit material retains its own depth ownership");
 require(!asset.vertices.empty()&&(m.materialFeatures&(1U<<24U)),"Layer capability reaches production material");
 require(m.textureSettings[0].wrapU=="repeat"&&m.textureSettings[4].wrapU=="clamp"&&m.textureSettings[4].wrapV=="repeat","Independent per-axis samplers reach material slots");
 require(m.textureSettings[0].mipPolicy=="none"&&m.textureSettings[4].mipFilter==TextureImportSettings::MipFilter::Nearest,"Layer mip sampling preserved");
 require(!m.styleMaskPixels.empty()&&m.styleMaskWidth>0,"Second layer image reaches owned slot");
 const auto packed=packMaterialSurfaceProfile(m);
 require(packed.rows[16][3]==0,"Unlit material defaults to disabled scene fog");
 auto displaySource=source;auto& displayProfile=displaySource["materials"][0]["extras"]["azureRenderMaterial"];
 displayProfile["radianceScale"]=.25;displayProfile["displayTransform"]="linear";
 const auto displayMaterial=load(displaySource).materials.at(0);const auto displayPacked=packMaterialSurfaceProfile(displayMaterial);
 require(displayMaterial.displayTransform==MaterialDisplayTransform::Linear&&displayPacked.rows[21][0]==1&&displayPacked.rows[19][3]==.25F,
  "Layered materials consume common radiance and display fields independently of surface ownership");
 displayProfile["displayTransform"]="scene";
 require(packMaterialSurfaceProfile(load(displaySource).materials.at(0)).rows[21][0]==0,"Layered scene display retains its neutral common tail");
 auto fogSource=source;auto& fogSurface=fogSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"];
 fogSurface["fogMode"]="scene";fogSurface["composite"]="additive";
 const auto fogMaterial=load(fogSource).materials.at(0);const auto fogPacked=packMaterialSurfaceProfile(fogMaterial);
 require(fogMaterial.unlitTextureLayers.fogMode==UnlitTextureLayers::FogMode::Scene&&fogPacked.rows[16][3]==1&&fogPacked.rows[15][3]==1,
  "Scene fog and additive scattering policy reach the production material table");
 auto distortionSource=source;auto& distortionSurface=distortionSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"];
 distortionSurface["baseUvDistortion"]={{"texture",1},{"channels","red"},
  {"uv",distortionSurface["layers"][0]["uv"]},{"scale",{.1,-.1}},{"bias",{.2,-.2}}};
 const auto distortionMaterial=load(distortionSource).materials.at(0);const auto distortionPacked=packMaterialSurfaceProfile(distortionMaterial);
 require(distortionPacked.rows[16][2]==1&&distortionPacked.rows[20]==std::array<float,4>{.1F,-.1F,.2F,-.2F},
  "Base UV distortion enable and remap reach material table");
 require(distortionMaterial.specularEmissivePixels==distortionMaterial.styleMaskPixels
  &&distortionMaterial.textureSettings[3].wrapU=="clamp"
  &&distortionMaterial.textureSettings[3].mipFilter==TextureImportSettings::MipFilter::Nearest,
  "Base UV distortion owns slot three and its sampler");
 require(packed.rows[0]==std::array<float,4>{1,1,0,0}&&packed.rows[2]==std::array<float,4>{0,.1F,0,.1F},"UV and time rows reach public material table");
 require(packed.rows[5]==std::array<float,4>{1,0,1.5F,0}&&packed.rows[6]==std::array<float,4>{1.3F,1.3F,1.3F,1},"Clock and straight tint packing");
 require(packed.rows[9]==std::array<float,4>{0,0,1,1},"Layer modes and soft intersection packing");
 auto coverageSource=source;auto& coverageSurface=coverageSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"];
 coverageSurface["coverageLayer"]={{"texture",1},{"sampleMode","red-as-alpha"},
  {"uv",coverageSurface["layers"][0]["uv"]},{"threshold",-.25},{"gain",2}};
 const auto coverageMaterial=load(coverageSource).materials.at(0);const auto coveragePacked=packMaterialSurfaceProfile(coverageMaterial);
 require(coveragePacked.rows[11][3]==1&&coveragePacked.rows[16]==std::array<float,4>{-.25F,2,0,0},
  "Coverage enable and remap reach the material table");
 require(coverageMaterial.shadowColorLutPixels==coverageMaterial.styleMaskPixels
  &&coverageMaterial.shadowColorLutWidth==2&&coverageMaterial.shadowColorLutHeight==2,
  "Coverage owns slot eight without lookup-table dimension rules");
 require(coverageMaterial.textureSettings[8].wrapU=="clamp"
  &&coverageMaterial.textureSettings[8].mipFilter==TextureImportSettings::MipFilter::Nearest,
  "Coverage texture preserves its own sampler");
 auto fadedSource=source;fadedSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["viewDepthFade"]=
  {{"near",{.5,1}},{"far",{100,150}}};
 const auto fadedPacked=packMaterialSurfaceProfile(load(fadedSource).materials.at(0));
 require(fadedPacked.rows[10]==std::array<float,4>{.5F,1,100,150}
  &&fadedPacked.rows[11]==std::array<float,4>{1,0,0,0},"View-depth fade uses reserved material rows");
 auto coloredSource=source;coloredSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["vertexColor"]=true;
 require(packMaterialSurfaceProfile(load(coloredSource).materials.at(0)).rows[11][1]==1,
  "Explicit vertex color consumption reaches the material table");
 auto document=MaterialData::defaults("azure.profile");
 auto litDocument=MaterialData::defaults("azure.profile");
 litDocument.surface={{"asset",{{"version","2.0"}}},{"materials",litSource["materials"]}};
 const auto litRestored=MaterialData::parse(litDocument.encode()).interpret({});
 require(litRestored.blendDepth.present&&litRestored.blendDepth.write
  &&litRestored.blendDepth.compare==AssetMaterial::BlendDepth::Compare::LessOrEqual,
  "Complete material documents preserve blend depth through save and interpretation");
 auto viewSource=source;auto& viewSurface=viewSource["materials"][0]["extras"]["azureRenderMaterial"]["surface"];
 viewSurface["viewCoverage"]={{"bias",1.23},{"exponent",1},{"invertWeight",0},{"weight",.988}};
 viewSurface["softIntersection"]["enabled"]=false;
 viewSurface["composite"]="additive";
 const auto viewPacked=packMaterialSurfaceProfile(load(viewSource).materials.at(0));
 require(viewPacked.rows[9][3]==0&&viewPacked.rows[11][2]==1
  &&viewPacked.rows[12]==std::array<float,4>{1.23F,1,0,.988F},"View coverage and explicit scene-depth bypass reach the material table");
 document.surface={{"asset",{{"version","2.0"}}},{"materials",source["materials"]},{"textures",source["textures"]},{"samplers",source["samplers"]}};
 const std::string baseId="11111111-1111-4111-8111-111111111111",maskId="22222222-2222-4222-8222-222222222222";
 document.textures={{"0",{{"asset",baseId},{"usage","albedo"}}},{"1",{{"asset",maskId},{"usage","albedo"}}}};
 const auto restored=MaterialData::parse(document.encode());
 auto depthDocument=document;
 depthDocument.surface["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["depthCompare"]="less-or-equal";
 const auto depthStandalone=MaterialData::parse(depthDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(depthStandalone.unlitTextureLayers.depthCompare==UnlitTextureLayers::DepthCompare::LessOrEqual
  &&packMaterialSurfaceProfile(depthStandalone).rows==packed.rows,
  "Saved complete documents preserve surface depth without changing the GPU material layout");
 auto overlayDocument=depthDocument;
 auto& overlaySurface=overlayDocument.surface["materials"][0]["extras"]["azureRenderMaterial"]["surface"];
 overlaySurface["submission"]="opaque-overlay";overlaySurface["composite"]="additive";
 overlaySurface["softIntersection"]["enabled"]=false;overlaySurface["colorBlendResponse"]="attenuate-emission";
 const auto overlayRestored=MaterialData::parse(overlayDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(overlayRestored).rows[15][3]==2.F
  &&overlayRestored.unlitTextureLayers.submission==UnlitTextureLayers::Submission::OpaqueOverlay,
  "Complete material documents preserve opaque overlay submission");
 auto distortionDocument=document;distortionDocument.surface["materials"]=distortionSource["materials"];
 const auto distortionStandalone=MaterialData::parse(distortionDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(distortionStandalone).rows==distortionPacked.rows
  &&distortionStandalone.specularEmissivePixels==distortionMaterial.specularEmissivePixels,
  "Complete document preserves base UV distortion pixels and parameters");
 auto coverageDocument=document;coverageDocument.surface["materials"]=coverageSource["materials"];
 const auto coverageStandalone=MaterialData::parse(coverageDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(coverageStandalone).rows==coveragePacked.rows
  &&coverageStandalone.shadowColorLutPixels==coverageMaterial.shadowColorLutPixels,
  "Complete document preserves independent coverage pixels and parameters");
 auto viewDocument=document;viewDocument.surface["materials"]=viewSource["materials"];
 const auto viewStandalone=MaterialData::parse(viewDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(viewStandalone).rows==viewPacked.rows,"Complete document preserves view coverage and scene-depth selection");
 require(viewStandalone.unlitTextureLayers.composite==UnlitTextureLayers::Composite::Additive,
  "Complete document preserves additive composition independently of GPU parameter rows");
 auto fadedDocument=document;fadedDocument.surface["materials"]=fadedSource["materials"];
 const auto fadedStandalone=MaterialData::parse(fadedDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(fadedStandalone).rows==fadedPacked.rows,
  "Complete material documents preserve view-depth fade");
 auto coloredDocument=document;coloredDocument.surface["materials"]=coloredSource["materials"];
 require(MaterialData::parse(coloredDocument.encode()).interpret(
  [&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");}).unlitTextureLayers.useVertexColor,
  "Complete material documents preserve explicit vertex color consumption");
 const auto interpreted=restored.interpret([&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(packMaterialSurfaceProfile(interpreted).rows==packed.rows,"Complete standalone material document carries layer contract");
 require(interpreted.textureSettings[4].wrapU=="clamp"&&interpreted.styleMaskPixels==m.styleMaskPixels,"Standalone layer sampler and pixels agree with model import");
 const auto metadata=[&](const char* name,const std::string& id,const Json& settings){
  std::ofstream(folder/(std::string(name)+".azmeta"))<<Json{{"schemaVersion",1},{"id",id},
   {"settings",{{"texture",settings}}},{"dependencies",Json::array()}}.dump();
 };
 metadata("base.png",baseId,{{"mipBias",-1.25}});metadata("mask.png",maskId,{{"mipBias",.75}});
 const auto biased=load(source).materials.at(0);
 require(biased.textureSettings[0].mipBias==-1.25F&&biased.textureSettings[4].mipBias==.75F,
  "Layer image metadata carries independent mip bias");
 require(biased.textureSettings[0].wrapU=="repeat"&&biased.textureSettings[4].wrapU=="clamp"
  &&biased.textureSettings[4].mipFilter==TextureImportSettings::MipFilter::Nearest,
  "Mip bias preserves glTF sampler ownership");
 const auto biasedDocument=restored.interpret([&](const std::string& id){return folder/(id==baseId?"base.png":"mask.png");});
 require(biasedDocument.textureSettings[0].mipBias==-1.25F&&biasedDocument.textureSettings[4].mipBias==.75F,
  "Complete material documents consume layer image mip bias");
 require(packMaterialSurfaceProfile(biased).rows==packed.rows,"Sampler bias leaves surface parameters intact");
 metadata("base.png",baseId,{{"mipBias",-1},{"wrapU","clamp"}});reject(source);
 std::filesystem::remove(folder/"base.png.azmeta");std::filesystem::remove(folder/"mask.png.azmeta");
 const auto patch=MaterialData::parse({{"schemaVersion",2},{"typeId","azure.pbr"},{"mode","parameters"},
  {"parameters",{{"emissiveStrength",1}}},{"textures",Json::object()}});
 bool patchRejected=false;
 try{(void)patch.interpret([&](const std::string&){return folder/"base.png";},&interpreted);}
 catch(const std::invalid_argument& e){patchRejected=std::string(e.what()).find("complete profile")!=std::string::npos;}
 require(patchRejected,"Typed layer parameters require a complete profile document");
 auto bound=asset;const auto slot=materialSlotIds(bound).at(0);const auto boundName=bound.materials[0].name;
 const auto materialPath=folder/"layers.azmat";std::ofstream(materialPath)<<document.encode().dump();
 MaterialBinding binding;binding.path=materialPath.string();binding.textures={{baseId,(folder/"base.png").string()},{maskId,(folder/"mask.png").string()}};
 applyMaterialBindings(bound,{{slot,binding}});
 require(packMaterialSurfaceProfile(bound.materials[0]).rows==packed.rows&&bound.materials[0].name==boundName,"Public slot binding preserves complete layers and source identity");
 applyMaterialBindings(analytic,{{materialSlotIds(analytic).at(0),binding}});
 RuntimeDiagnostics::instance().visitMessages([&](const auto& messages) {
     require(!messages.empty()&&messages.back().find("surface.layers[0].noise-band")!=std::string::npos,
         "Image replacement reports the discarded procedural source");
 });
 require(materialWorldDisplacementMargin(analytic)==0.F
     &&MaterialPushConstants(analytic.materials.at(0),2).styleParameters[0]==0.F,
     "A normal image replacement clears displacement and its culling margin");
 auto reduced=document;auto& reducedProfile=reduced.surface["materials"][0]["extras"]["azureRenderMaterial"];
 reducedProfile["features"]={"unlit-surface"};reducedProfile["surface"]={{"schemaVersion",1},{"lighting","unlit"}};
 std::ofstream(materialPath)<<reduced.encode().dump();
 std::size_t previousMessageCount=0;
 RuntimeDiagnostics::instance().visitMessages([&](const auto& messages){previousMessageCount=messages.size();});
 applyMaterialBindings(bound,{{slot,binding}});
 RuntimeDiagnostics::instance().visitMessages([&](const auto& messages){
  require(messages.size()==previousMessageCount+1&&messages.back().find("unlit-texture-layers")!=std::string::npos,
   "Full replacement reports lost layer semantics");
 });
 RenderSettings settings;
 const Json frame={{"schemaVersion",1},{"exposureGain",2},{"saturation",.5},{"colorGain",{.5,1,2}}};
 decodeLevelRenderSettings(settings,{{"schemaVersion",20},{"unlitEffects",frame}});
 const auto encoded=encodeLevelRenderSettings(settings);
 require(encoded.at("unlitEffects")==frame,"Frame parameters round-trip in level documents");
 for(const Json& bad:Json::array({nullptr,true,{{"schemaVersion",1},{"exposureGain",true},{"saturation",1},{"colorGain",{1,1,1}}},
  {{"schemaVersion",1},{"exposureGain",-1},{"saturation",1},{"colorGain",{1,1,1}}},
  {{"schemaVersion",1},{"exposureGain",1},{"saturation",1},{"colorGain",{1,1}}}})) {
  bool failed=false;try{decodeLevelRenderSettings(settings,{{"schemaVersion",20},{"unlitEffects",bad}});}catch(const std::exception&){failed=true;}
  require(failed&&encodeLevelRenderSettings(settings)==encoded,"Invalid frame decoding is transactional");
 }
 bool oldVersionRejected=false;try{decodeLevelRenderSettings(settings,{{"schemaVersion",19},{"unlitEffects",frame}});}catch(const std::exception&){oldVersionRejected=true;}
 require(oldVersionRejected&&encodeLevelRenderSettings(settings)==encoded,"Frame settings require version 20 without mutating the target");
 auto invalid=source;
 for(const char* mode:{"OPAQUE","MASK"}){invalid=source;invalid["materials"][0]["alphaMode"]=mode;reject(invalid);}
 invalid=source;invalid["materials"][0]["extras"]["azureRenderMaterial"]["features"]={"unlit-surface"};reject(invalid);
 invalid=source;invalid["materials"][0]["extras"]["azureRenderMaterial"]["features"]={"unlit-texture-layers"};reject(invalid);
 for(const char* feature:{"emissive-mask","surface-ao","scene-refraction","hair-anisotropy"}) {invalid=source;invalid["materials"][0]["extras"]["azureRenderMaterial"]["features"].push_back(feature);reject(invalid);}
 invalid=source;invalid["textures"][1]["source"]=-1;reject(invalid);
 invalid=source;invalid["textures"][1]["sampler"]=999;reject(invalid);
 invalid=source;invalid["samplers"][1]["magFilter"]=9728;reject(invalid);
 invalid=source;invalid["textures"][0]["extensions"]["KHR_texture_transform"]={{"offset",{0,0}}};reject(invalid);
 invalid=source;invalid["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"]={.5,1,1,1};reject(invalid);
 invalid=source;invalid["materials"][0]["normalTexture"]={{"index",0}};reject(invalid);
 require(packMaterialSurfaceProfile(load(source).materials.at(0)).rows==packed.rows,"Failed loads leave reusable asset interpretation intact");
 std::cout<<"Passed "<<checks<<" unlit material checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
