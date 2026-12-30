#include "assets/GltfLoader.hpp"
#include "assets/TextureImportSettings.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/MaterialRefractionFlow.hpp"
#include "assets/MaterialData.hpp"
#include "StylizedToonImport.hpp"
#include "EnvironmentUnlitImport.hpp"
#include "resources/ResourceLocator.hpp"
#include <stb_image_write.h>
#include <webp/encode.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
using namespace azurerender;
int main(){const auto root=std::filesystem::temp_directory_path()/("azure-texture-import-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));try{
 std::filesystem::create_directories(root);std::ifstream input(ResourceLocator().publicAsset("test_model.gltf"));nlohmann::json source;input>>source;
 const int texture=source.at("materials")[0].at("normalTexture").at("index").get<int>();const int image=source.at("textures")[texture].at("source").get<int>();
 source["images"][image]["uri"]="normal.png";
 const unsigned char pixels[]={128,128,255,255,128,128,255,255,128,128,255,255,128,128,255,255};
 if(!stbi_write_png((root/"normal.png").string().c_str(),2,2,4,pixels,8))throw std::runtime_error("Cannot create image fixture");
 // Authored neutral textures retain their direction; missing textures use geometry.
 auto withoutNormal=source;withoutNormal["materials"][0].erase("normalTexture");
 std::ofstream(root/"without-normal.gltf")<<withoutNormal.dump();
 std::ofstream(root/"with-normal.gltf")<<source.dump();
 const auto noNormal=loadGltfAsset((root/"without-normal.gltf").string());
 const auto withNormal=loadGltfAsset((root/"with-normal.gltf").string());
 checkStylizedToonImport(root, source, texture);
 checkEnvironmentUnlitImport(root, source, texture);
 {
     if (!withNormal.primitives.at(0).castsShadows) throw std::runtime_error("Expected default shadow casting");
     auto scene = source;
     auto& draws = scene["meshes"][0]["primitives"];
     const auto first = draws[0];
     draws = nlohmann::json::array({first, first});
     auto& flag = draws[0]["extras"]["azureCastShadows"];
     const auto reload = [&] {
         std::ofstream(root/"casters.gltf") << scene.dump();
         return loadGltfAsset((root/"casters.gltf").string());
     };
     flag = false;
     const auto split = reload();
     if (split.primitives.at(0).castsShadows || !split.primitives.at(1).castsShadows ||
         split.primitives[0].materialIndex != split.primitives[1].materialIndex)
         throw std::runtime_error("Casting must be independent for primitives sharing a material");
     flag = 0;
     bool rejected = false;
     try { (void)reload(); }
     catch (const std::exception& e) { rejected = std::string(e.what()).find("azureCastShadows") != std::string::npos; }
     if (!rejected) throw std::runtime_error("Expected a typed primitive casting flag");
 }
 if(noNormal.materials[0].normalTexturePresent||!withNormal.materials[0].normalTexturePresent)
  throw std::runtime_error("Normal texture presence must distinguish fallback from authored neutral pixels");
 if(packMaterialSurfaceProfile(noNormal.materials[0]).rows[22][0]!=1.F||packMaterialSurfaceProfile(withNormal.materials[0]).rows[22][0]!=0.F)
  throw std::runtime_error("Normal provenance must reach the versioned GPU table");
 auto normalOverride=MaterialData::defaults("azure.pbr");normalOverride.parameterOverride=true;
 {
     const auto flags=packMaterialSurfaceProfile(withNormal.materials[0]).rows[22];
     if(flags[2]!=0.F||flags[3]!=0.F)throw std::runtime_error("RGB normals must stay unchanged by default");
     const auto sample=[&](const nlohmann::json& config,double scale=1.) {
         auto scene=source;
         auto& normal=scene["materials"][0]["normalTexture"];
         normal["extras"]["azureNormalXY"]=config;
         normal["scale"]=scale;
         std::ofstream(root/"decode-xy.gltf")<<scene.dump();
         return loadGltfAsset((root/"decode-xy.gltf").string()).materials[0];
     };
     const nlohmann::json config={{"schemaVersion",1},{"deadZone",.012}};
     const auto xy=sample(config);
     const auto xyFlags=packMaterialSurfaceProfile(xy).rows[22];
     if(xyFlags[2]!=1.F||xyFlags[3]!=.012F||xy.normalPixels!=withNormal.materials[0].normalPixels
             ||xy.textureSettings[1].semantic()!=TextureFilterSemantic::Linear)
         throw std::runtime_error("XY mapping must decode after filtering");
     if(!normalOverride.interpret([](const std::string&){return std::filesystem::path{};},&xy).normalXYDeadZone)
         throw std::runtime_error("Parameter override must retain normal decoding");
     auto replace=normalOverride;
     replace.textures["normal"]={{"asset","12000000-abcd-4000-abcd-3456789abcde"},{"usage","normal"}};
     if(replace.interpret([&](const std::string&){return root/"normal.png";},&xy).normalXYDeadZone)
         throw std::runtime_error("A new RGB normal must clear previous XY decoding");
     if(packMaterialSurfaceProfile(sample({{"schemaVersion",1},{"deadZone",0}})).rows[22][2]!=1.F)
         throw std::runtime_error("A zero dead zone must still reconstruct Z");
     const auto rejectXY=[&](const nlohmann::json& invalid,double scale=1.) {
         try {(void)sample(invalid,scale);}catch(const std::exception&) {return;}
         throw std::runtime_error("Malformed XY normal configuration accepted");
     };
     rejectXY(config,.5);
     rejectXY({{"schemaVersion",1}});
     rejectXY({{"schemaVersion",2},{"deadZone",.2}});
     rejectXY({{"schemaVersion",1},{"deadZone",-.1}});
     rejectXY({{"schemaVersion",1},{"deadZone",1}});
     rejectXY({{"schemaVersion",1},{"deadZone",true}});
     rejectXY({{"schemaVersion",1},{"deadZone",0},{"typo",0}});
     auto invalid=noNormal.materials[0];invalid.normalXYDeadZone=.1F;
     bool failed=false;
     try {(void)packMaterialSurfaceProfile(invalid);}catch(const std::invalid_argument&) {failed=true;}
     if(!failed)throw std::runtime_error("Missing normal image accepted for XY decoding");
 }
 const auto unusedImage=[](const std::string&){return std::filesystem::path{};};
 if(!normalOverride.interpret(unusedImage,&withNormal.materials[0]).normalTexturePresent
     ||normalOverride.interpret(unusedImage,&noNormal.materials[0]).normalTexturePresent
     ||MaterialData::defaults("azure.pbr").interpret(unusedImage).normalTexturePresent)
  throw std::runtime_error("Parameter overrides preserve normal provenance and complete replacements declare absence");
 // Independent profile images exercise all GLB alignment remainders.
 for(unsigned padding=0;padding<4;++padding){
  auto document=MaterialData::defaults("azure.profile");
  std::map<std::string,std::filesystem::path> images;
  document.surface["textures"]=nlohmann::json::array({{{"source",0}},{{"source",1}},{{"source",2}}});
  auto& material=document.surface["materials"][0];
  material["pbrMetallicRoughness"]={{"baseColorTexture",{{"index",0}}}};
  material["normalTexture"]={{"index",1}};material["emissiveTexture"]={{"index",2}};
  for(unsigned index=0;index<3;++index){
   const auto id=std::string("00000000-0000-4000-8000-00000000000")+char('1'+index);
   const auto path=root/("profile-"+std::to_string(index)+".png");
   std::filesystem::copy_file(root/"normal.png",path,std::filesystem::copy_options::overwrite_existing);
   {std::ofstream suffix(path,std::ios::binary|std::ios::app);for(unsigned i=0;i<(padding+index)%4;++i)suffix.put('\0');}
   document.textures[std::to_string(index)]={{"asset",id},{"usage",index==0?"albedo":index==1?"normal":"emissive"}};
   images[id]=path;
  }
  const auto imported=document.interpret([&](const auto& id){return images.at(id);});
  const std::vector<std::uint8_t> expected(std::begin(pixels),std::end(pixels));
  if(imported.baseColorPixels!=expected||imported.normalPixels!=expected||imported.specularEmissivePixels!=expected)
   throw std::runtime_error("Profile image byte ranges or alignment changed decoded pixels");
  {std::ofstream broken(images.begin()->second,std::ios::binary|std::ios::trunc);broken<<"bad";}
  bool rejected=false;try{(void)document.interpret([&](const auto& id){return images.at(id);});}catch(const std::exception&){rejected=true;}
  if(!rejected)throw std::runtime_error("Invalid profile image must be rejected before material publication");
 }
 std::ofstream(root/"model.gltf")<<source.dump();
 // Material factors use nearest quantization on both image and constant paths.
 const unsigned char whitePixels[]={255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255};
 if(!stbi_write_png((root/"white.png").string().c_str(),2,2,4,whitePixels,8))throw std::runtime_error("Cannot create white factor fixture");
 auto factorSource=source;
 const auto whiteImage=factorSource["images"].size();factorSource["images"].push_back({{"uri","white.png"}});
 const auto whiteTexture=factorSource["textures"].size();factorSource["textures"].push_back({{"source",whiteImage}});
 auto& factorPbr=factorSource["materials"][0]["pbrMetallicRoughness"];factorPbr.erase("baseColorTexture");
 const auto checkFactor=[&](const nlohmann::json& factor,const std::array<unsigned char,4>& expected){
     factorPbr["baseColorFactor"]=factor;factorPbr.erase("baseColorTexture");
     std::ofstream(root/"constant-factor.gltf")<<factorSource.dump();
     const auto constant=loadGltfAsset((root/"constant-factor.gltf").string());
     for(std::size_t pixel=0;pixel<constant.materials[0].baseColorPixels.size();++pixel)
         if(constant.materials[0].baseColorPixels[pixel]!=expected[pixel%4])
             throw std::runtime_error("Untextured linear baseColorFactor must use nearest sRGB/linear-alpha byte quantization");
     factorPbr["baseColorTexture"]={{"index",whiteTexture}};
     std::ofstream(root/"white-texture-factor.gltf")<<factorSource.dump();
     const auto textured=loadGltfAsset((root/"white-texture-factor.gltf").string());
     if(textured.materials[0].baseColorPixels!=constant.materials[0].baseColorPixels)
         throw std::runtime_error("White texture and untextured baseColorFactor must share quantization semantics");
 };
 auto defaultWhite=factorSource;defaultWhite["materials"][0]["pbrMetallicRoughness"].erase("baseColorFactor");
 std::ofstream(root/"default-white.gltf")<<defaultWhite.dump();
 if(loadGltfAsset((root/"default-white.gltf").string()).materials[0].baseColorPixels!=std::vector<std::uint8_t>(16,255))
     throw std::runtime_error("Untextured default-white material must preserve all four channels at byte 255");
 checkFactor({.0005,.003,.01,.5},{2,10,25,128});
 checkFactor({1,1,1,1},{255,255,255,255});
 checkFactor({.18,.04,.7,1},{118,56,218,255});
 checkFactor({0,0,0,0},{0,0,0,0});
 // Standard samplers remain per texture binding and precede explicit image overrides.
 auto samplerSource=source;
 samplerSource["materials"][0]["name"]="GenericSamplerFixture";
 for(int minFilter:{9728,9729,9984,9985,9986,9987})for(int magFilter:{9728,9729}) {
  samplerSource["samplers"]=nlohmann::json::array({{{"minFilter",minFilter},{"magFilter",magFilter},{"wrapS",33071},{"wrapT",33648}}});
  samplerSource["textures"][texture]["sampler"]=0;std::ofstream(root/"sampler.gltf")<<samplerSource.dump();
  const auto imported=loadGltfAsset((root/"sampler.gltf").string());const auto& declared=imported.materials[0].textureSettings[1];const auto actualSampler=declared.sampler(4,16);
  const bool nearest=minFilter==9728||minFilter==9984||minFilter==9986;
  if(actualSampler.filter!=(nearest?VK_FILTER_NEAREST:VK_FILTER_LINEAR)
      ||actualSampler.effectiveMagFilter()!=(magFilter==9728?VK_FILTER_NEAREST:VK_FILTER_LINEAR)
      ||actualSampler.mipmapLinear!=(minFilter==9986||minFilter==9987)
      ||actualSampler.addressU!=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE||actualSampler.addressV!=VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
      ||(declared.mipPolicy=="none")!=(minFilter==9728||minFilter==9729))throw std::runtime_error("glTF sampler filtering and wrapping must reach ordinary material slots");
 }
 for(int invalidSampler:{-2,2}) {
  auto invalid=samplerSource;invalid["textures"][texture]["sampler"]=invalidSampler;std::ofstream(root/"invalid-sampler.gltf")<<invalid.dump();
  bool rejected=false;try{(void)loadGltfAsset((root/"invalid-sampler.gltf").string());}catch(const std::exception&){rejected=true;}
  if(!rejected)throw std::runtime_error("Invalid glTF sampler references must fail");
 }
 auto absent=samplerSource;absent["textures"][texture].erase("sampler");
 std::ofstream(root/"absent-sampler.gltf")<<absent.dump();
 const auto absentMaterial=loadGltfAsset((root/"absent-sampler.gltf").string());
 if(absentMaterial.materials[0].textureSettings[1].describe()!=AssetMaterial{}.textureSettings[1].describe())
  throw std::runtime_error("Absent glTF sampler must retain material defaults");
 auto split=samplerSource;split["samplers"]=nlohmann::json::array({{{"minFilter",9985},{"magFilter",9728}},{{"minFilter",9986},{"magFilter",9729}}});
 split["materials"].push_back(split["materials"][0]);
 const auto secondTexture=split["textures"].size();split["textures"].push_back({{"source",image},{"sampler",1}});
 split["materials"][1]["normalTexture"]["index"]=secondTexture;
 std::ofstream(root/"split-samplers.gltf")<<split.dump();
 const auto splitAsset=loadGltfAsset((root/"split-samplers.gltf").string());
 if(splitAsset.materials[0].normalPixels!=splitAsset.materials[1].normalPixels
     ||splitAsset.materials[0].textureSettings[1].sampler(4,16).effectiveMagFilter()!=VK_FILTER_NEAREST
     ||splitAsset.materials[1].textureSettings[1].sampler(4,16).effectiveMagFilter()!=VK_FILTER_LINEAR)
  throw std::runtime_error("Shared glTF image must retain per-binding samplers");
 std::ofstream(root/"normal.png.azmeta")<<nlohmann::json{{"schemaVersion",1},{"id","00000000-0000-4000-8000-000000000001"},{"settings",{{"texture",{{"mipBias",-.5}}}}},{"dependencies",nlohmann::json::array()}}.dump();
 const auto partial=loadGltfAsset((root/"split-samplers.gltf").string());
 if(partial.materials[0].textureSettings[1].mipBias!=-.5F
     ||partial.materials[0].textureSettings[1].sampler(4,16).effectiveMagFilter()!=VK_FILTER_NEAREST
     ||partial.materials[1].textureSettings[1].sampler(4,16).effectiveMagFilter()!=VK_FILTER_LINEAR)
  throw std::runtime_error("Partial image metadata must retain undeclared glTF sampler fields");
 std::filesystem::remove(root/"normal.png.azmeta");
 for(const char* field:{"minFilter","magFilter","wrapS"}) {
  auto invalid=samplerSource;invalid["samplers"][0][field]=12345;std::ofstream(root/"invalid-filter.gltf")<<invalid.dump();
  bool rejected=false;try{(void)loadGltfAsset((root/"invalid-filter.gltf").string());}catch(const std::exception&){rejected=true;}
  if(!rejected)throw std::runtime_error("Invalid glTF sampler enums must fail");
 }
 auto lookup=samplerSource;
 if(!stbi_write_png((root/"lookup.png").string().c_str(),4,1,4,pixels,16))throw std::runtime_error("Cannot create lookup sampler fixture");
 lookup["images"][image]["uri"]="lookup.png";
 lookup["materials"][0]["occlusionTexture"]={{"index",texture}};
 lookup["materials"][0]["extras"]["azureRenderMaterial"]={{"schemaVersion",2},{"class","generic"},{"features",{"diffuse-ramp"}},
     {"diffuseRamp",{{"schemaVersion",1},{"texture",texture}}}};
 std::ofstream(root/"lookup-sampler.gltf")<<lookup.dump();
 const auto lookupAsset=loadGltfAsset((root/"lookup-sampler.gltf").string());
 const auto& lookupSettings=lookupAsset.materials[0].textureSettings[4];
 if(lookupSettings.mipPolicy!="none"||lookupSettings.wrapU!="clamp"||lookupSettings.wrapV!="clamp"
     ||lookupSettings.sampler(1,1).effectiveMagFilter()!=VK_FILTER_LINEAR)
  throw std::runtime_error("Dedicated lookup sampling must retain ownership when a standard slot shares its image");
 std::ofstream(root/"lookup.png.azmeta")<<nlohmann::json{{"schemaVersion",1},{"id","00000000-0000-4000-8000-000000000002"},
     {"settings",{{"texture",{{"schemaVersion",2},{"magFilter","nearest"}}}}},{"dependencies",nlohmann::json::array()}}.dump();
 bool lookupRejected=false;try{(void)loadGltfAsset((root/"lookup-sampler.gltf").string());}catch(const std::exception&){lookupRejected=true;}
 if(!lookupRejected)throw std::runtime_error("Independent magnification metadata must obey fixed lookup ownership");
 std::filesystem::remove(root/"lookup.png.azmeta");
 const auto settings=TextureImportSettings::parse({{"usage","normal"},{"wrapV","clamp"},{"filter","nearest"},{"mipPolicy","none"}});
 std::ofstream(root/"normal.png.azmeta")<<nlohmann::json{{"schemaVersion",1},{"id","00000000-0000-4000-8000-000000000001"},{"settings",{{"texture",{{"filter","nearest"}}}}},{"dependencies",nlohmann::json::array()}}.dump();
 const auto inherited=loadGltfAsset((root/"model.gltf").string());
 if(inherited.materials[0].textureSettings[1].usage!="normal"||inherited.materials[0].textureSettings[1].colorSpace!="linear")throw std::runtime_error("Sampler-only settings must preserve the normal slot's semantic defaults");
 std::ofstream(root/"normal.png.azmeta")<<nlohmann::json{{"schemaVersion",1},{"id","00000000-0000-4000-8000-000000000001"},{"settings",{{"texture",settings.describe()}}},{"dependencies",nlohmann::json::array()}}.dump();
 const auto asset=loadGltfAsset((root/"model.gltf").string());const auto& actual=asset.materials[0].textureSettings[1];
 if(actual.describe()!=settings.describe())throw std::runtime_error("Image import settings must reach the normal material slot");
 if(actual.semantic()!=TextureFilterSemantic::Normal||actual.sampler(1,8).addressV!=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE)throw std::runtime_error("Material sampling must consume normal settings");
 unsigned char* webp=nullptr;const auto webpSize=WebPEncodeLosslessRGBA(pixels,2,2,8,&webp);
 if(!webpSize)throw std::runtime_error("Cannot create WebP material fixture");
 {std::ofstream file(root/"normal.webp",std::ios::binary);file.write(reinterpret_cast<const char*>(webp),webpSize);}WebPFree(webp);
 source["images"][image]["uri"]="normal.webp";std::ofstream(root/"webp.gltf")<<source.dump();
 const auto webpAsset=loadGltfAsset((root/"webp.gltf").u8string());
 if(webpAsset.materials[0].normalPixels!=asset.materials[0].normalPixels)throw std::runtime_error("External WebP must reach the same production normal texture pixels");
 const float linearNormal[]={.5F,.5F,1.F,.5F,.5F,1.F,.5F,.5F,1.F,.5F,.5F,1.F};
 if(!stbi_write_hdr((root/"normal.hdr").string().c_str(),2,2,3,linearNormal))throw std::runtime_error("Cannot create linear normal fixture");
 source["images"][image]["uri"]="normal.hdr";std::ofstream(root/"linear.gltf")<<source.dump();
 const auto linearAsset=loadGltfAsset((root/"linear.gltf").u8string());
 if(linearAsset.materials[0].normalPixels[0]!=128||linearAsset.materials[0].normalPixels[1]!=128)throw std::runtime_error("Linear floating-point normal data must avoid color gamma encoding");
 source["materials"][0]["alphaMode"]="BLEND";
 source["materials"][0]["extras"]["azureRenderMaterial"]={{"schemaVersion",2},{"class","generic"},{"features",{"scene-refraction"}},
     {"sceneRefraction",{{"texture",texture},{"uvTransform",{.7,.7,0,0}},{"tint",{.8,.9,1,1}},{"contribution",.8},{"brightness",.271},{"distortionStrength",.008}}}};
 std::ofstream(root/"glass.gltf")<<source.dump();
 const auto glass=loadGltfAsset((root/"glass.gltf").u8string());const auto& g=glass.materials[0];
 if(!(g.materialFeatures&1024U)||g.styleMaskPixels!=linearAsset.materials[0].normalPixels
     ||std::abs(g.hairParameters[0]-.8F)>1e-6F||std::abs(g.hairParameters[1]-.271F)>1e-6F||g.styleParameters[0]!=.7F)
     throw std::runtime_error("Named scene refraction must preserve linear distortion pixels and typed parameters");
 if(g.lamShadowColor[3]!=0.F)throw std::runtime_error("Glass must default to full specular replacement");
 auto reflective=source;
 reflective["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"]["environmentRetention"]=.625;
 std::ofstream(root/"reflective-glass.gltf")<<reflective.dump();
 const auto retained=loadGltfAsset((root/"reflective-glass.gltf").u8string());
 if(retained.materials[0].lamShadowColor[3]!=.625F||retained.materials[0].hairParameters!=g.hairParameters
     ||retained.materials[0].matcapColor!=g.matcapColor||retained.materials[0].styleParameters!=g.styleParameters)
     throw std::runtime_error("Retained glass environment must be independent of the transmitted color");
 auto flowing=source;
 flowing["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"]["environmentRetention"]=1;
 const auto flowImage=flowing["images"].size();
 const auto flowTexture=flowing["textures"].size();
 flowing["images"].push_back({{"uri","normal.png"}});
 flowing["textures"].push_back({{"source",flowImage}});
 auto& flow=flowing["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"]["flow"];
 flow={{"texture",flowTexture},{"primaryVelocity",{0.F,.1F}},{"secondaryVelocity",{0.F,-5.F}},{"secondaryStrength",.25F}};
 std::ofstream(root/"flowing-glass.gltf")<<flowing.dump();
 const auto moving=loadGltfAsset((root/"flowing-glass.gltf").u8string());
 const auto& m=moving.materials[0];
 if(m.lamShadowColor[3]!=1.F||m.styleMaskPixels!=g.styleMaskPixels||m.hairDataPixels!=asset.materials[0].normalPixels
     ||m.hairParameters[3]!=1.25F||m.featureParameters!=std::array<float,4>{0.F,.1F,0.F,-5.F})
     throw std::runtime_error("Flowing glass requires two independent height maps and velocities");
 if(RefractionOscillation::from(m).angularSpeed!=0)
     throw std::runtime_error("Legacy flow must not oscillate");
 flow["oscillation"]={.1,-.2,6};
 std::ofstream(root/"wave-glass.gltf")<<flowing.dump();
 const auto waved=loadGltfAsset((root/"wave-glass.gltf").u8string());
 const auto& surface=waved.materials.at(0);
 const auto wave=RefractionOscillation::from(surface);
 auto shifted=surface.styleParameters;
 wave.apply(shifted,3.141592653589793/12.);
 if(surface.featureParameters!=m.featureParameters||surface.styleParameters!=m.styleParameters||
     std::abs(shifted[2]-m.styleParameters[2]-.1F)>1e-5F||std::abs(shifted[3]-m.styleParameters[3]+.2F)>1e-5F)
     throw std::runtime_error("Flow oscillation must offset the shared UV without altering either velocity");
 for(const auto& bad:nlohmann::json::parse(R"([[1,2],[1.1,0,6],[0,0,-1025],[0,true,1],false])")){
     flow["oscillation"]=bad;
     std::ofstream(root/"bad-wave.gltf")<<flowing.dump();
     bool rejected=false;
     try{(void)loadGltfAsset((root/"bad-wave.gltf").u8string());}catch(const std::exception&){rejected=true;}
     if(!rejected)throw std::runtime_error("Invalid flow oscillation accepted");
 }
 flow.erase("oscillation");
 flow["texture"]=-1;
 std::ofstream(root/"invalid-flowing-glass.gltf")<<flowing.dump();bool flowRejected=false;
 try{(void)loadGltfAsset((root/"invalid-flowing-glass.gltf").u8string());}catch(const std::exception&){flowRejected=true;}
 if(!flowRejected)throw std::runtime_error("Flowing glass requires a valid second texture");
 for(const char* parameter:{"contribution","environmentRetention"})
 for(const auto bad:nlohmann::json::array({-1,2,"wrong",true})) {
     auto invalid=source;invalid["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"][parameter]=bad;
     std::ofstream(root/"invalid-glass.gltf")<<invalid.dump();bool rejected=false;
     try{(void)loadGltfAsset((root/"invalid-glass.gltf").u8string());}catch(const std::exception&){rejected=true;}
     if(!rejected)throw std::runtime_error("Invalid refraction weight must be rejected");
 }
 auto missing=source;missing["textures"][texture]["source"]=-1;
 std::ofstream(root/"missing-glass.gltf")<<missing.dump();bool missingRejected=false;
 try{(void)loadGltfAsset((root/"missing-glass.gltf").u8string());}catch(const std::exception&){missingRejected=true;}
 if(!missingRejected)throw std::runtime_error("Required refraction image cannot silently use a fallback");
 source["materials"][0]["alphaMode"]="OPAQUE";std::ofstream(root/"opaque-glass.gltf")<<source.dump();bool rejected=false;
 try{(void)loadGltfAsset((root/"opaque-glass.gltf").u8string());}catch(const std::exception&){rejected=true;}
 if(!rejected)throw std::runtime_error("Scene refraction requires the transparent queue");
 // Independent RGBA inputs must survive the production loader unchanged.
 const unsigned char sdfPixels[]={32,96,160,224,32,96,160,224,32,96,160,224,32,96,160,224};
 const unsigned char maskPixels[]={17,83,149,215,17,83,149,215,17,83,149,215,17,83,149,215};
 stbi_write_png((root/"face-sdf.png").string().c_str(),2,2,4,sdfPixels,8);
 stbi_write_png((root/"face-mask.png").string().c_str(),2,2,4,maskPixels,8);
 auto face=source;face["materials"][0]["alphaMode"]="OPAQUE";
 const auto addTexture=[&](const char* uri){const int im=static_cast<int>(face["images"].size());face["images"].push_back({{"uri",uri}});
     const int tx=static_cast<int>(face["textures"].size());face["textures"].push_back({{"source",im}});return tx;};
 const int sdf=addTexture("face-sdf.png"),mask=addTexture("face-mask.png"),ramp=addTexture("face-sdf.png");
 face["nodes"].push_back({{"name","FaceHead"}});
 face["materials"][0]["extras"]["azureRenderMaterial"]={{"schemaVersion",2},{"class","face"},{"features",{"face-sdf-eligible"}},
     {"faceSdf",{{"schemaVersion",2},{"texture",sdf},{"maskTexture",mask},{"rampTexture",ramp},{"texCoord",0},{"headNode","FaceHead"},
         {"headBasis",{1,0,0,0,1,0,0,0,1}},{"lightAdjustment",{0,0,0}}}}};
 std::ofstream(root/"face.gltf")<<face.dump();
 const auto dualFace=loadGltfAsset((root/"face.gltf").u8string());const auto& f=dualFace.materials[0];
 auto maskedRim=face;
 maskedRim["materials"][0]["extras"]["azureRenderMaterial"]["nprDiffuse"]={
     {"schemaVersion",1},{"shadowScale",1},{"lightingInputs","host-scene-radiance"},
     {"shadowMask","none"},{"baseAo","one"},{"shadowAlbedo","base-color"},{"rimResponse","face-masked"}};
 std::ofstream(root/"masked-rim.gltf")<<maskedRim.dump();
 const auto rimFace=loadGltfAsset((root/"masked-rim.gltf").u8string()).materials[0];
 if(static_cast<unsigned>(rimFace.nprDiffuse.rimResponse)!=2||packMaterialSurfaceProfile(rimFace).rows[1][0]!=2)
     throw std::runtime_error("Face-masked rim must retain its explicit typed response");
 auto documentProfile=maskedRim["materials"][0]["extras"]["azureRenderMaterial"];
 documentProfile["faceSdf"]["texture"]=0;documentProfile["faceSdf"]["maskTexture"]=1;documentProfile["faceSdf"]["rampTexture"]=2;
 const nlohmann::json rimSurface={{"asset",{{"version","2.0"}}},{"nodes",{{{"name","FaceHead"}}}},
     {"textures",{{{"source",0}},{{"source",1}},{{"source",2}}}},
     {"materials",{{{"extras",{{"azureRenderMaterial",documentProfile}}}}}}};
 const std::array<std::string,3> imageIds={"11111111-1111-1111-1111-111111111111","22222222-2222-2222-2222-222222222222","33333333-3333-3333-3333-333333333333"};
 nlohmann::json documentTextures=nlohmann::json::object();
 for(std::size_t index=0;index<imageIds.size();++index)documentTextures[std::to_string(index)]={{"asset",imageIds[index]},{"usage","linear"}};
 const nlohmann::json rimDocument={{"schemaVersion",3},{"typeId","azure.profile"},
     {"parameters",nlohmann::json::object()},{"textures",documentTextures},{"surface",rimSurface}};
 const auto rimData=MaterialData::parse(rimDocument);
 std::ofstream(root/"face-rim.azurematerial")<<rimData.encode();
 std::ifstream reopenedRim(root/"face-rim.azurematerial");nlohmann::json reopenedRimJson;reopenedRim>>reopenedRimJson;reopenedRim.close();
 const auto reopenedRimMaterial=MaterialData::parse(reopenedRimJson).interpret([&](const auto& id){return root/(id==imageIds[1]?"face-mask.png":"face-sdf.png");});
 if(reopenedRimJson!=rimDocument||reopenedRimMaterial.nprDiffuse.rimResponse!=rimFace.nprDiffuse.rimResponse)
     throw std::runtime_error("Complete face-masked material documents must survive save and reopen");
 const auto inheritedRim=MaterialData::parse({{"schemaVersion",2},{"mode","parameters"},{"typeId","azure.pbr"},
     {"parameters",{{"emissiveStrength",.25}}},{"textures",nlohmann::json::object()}}).interpret(
         [](const auto&){return std::filesystem::path();},&rimFace);
 if(inheritedRim.nprDiffuse.rimResponse!=rimFace.nprDiffuse.rimResponse||packMaterialSurfaceProfile(inheritedRim).rows[1][0]!=2)
     throw std::runtime_error("Parameter edits must retain the inherited face response");
 auto radialRim=maskedRim;
 auto& radialMaterial=radialRim["materials"][0];
 radialMaterial["alphaMode"]="BLEND";
 auto& profile=radialMaterial["extras"]["azureRenderMaterial"];
 profile["class"]="generic";
 profile["features"]=nlohmann::json::array();
 profile.erase("faceSdf");
 auto& radial=profile["nprDiffuse"];
 radial["rimResponse"]="view-facing";
 radial["lightingNormal"]="origin-radial-horizontal";
 radial["rimOrigin"]={{"schemaVersion",1},{"node","FaceHead"}};
 radial["transparentHighlights"]=true;
 const auto radialPath=root/"radial-material.gltf";
 std::ofstream(radialPath)<<radialRim.dump();
 const auto radialAsset=loadGltfAsset(radialPath.u8string());
 const auto packedRadial=packMaterialSurfaceProfile(radialAsset.materials[0]);
 if(packedRadial.rows[3][2]!=1||packedRadial.rows[3][3]!=1)
     throw std::runtime_error("A radial blended material must retain both lighting controls");
 auto screenRim=radialRim;
 auto& screenProfile=screenRim["materials"][0]["extras"]["azureRenderMaterial"]["nprDiffuse"];
 screenProfile["lightingNormal"]="screen-surface";
 screenProfile.erase("rimOrigin");
 std::ofstream(root/"screen-normal.gltf")<<screenRim.dump();
 auto screenMaterial=loadGltfAsset((root/"screen-normal.gltf").u8string()).materials[0];
 if(!screenMaterial.nprDiffuse.screenLightingNormal||screenMaterial.nprDiffuse.radialLightingNormal
     ||packMaterialSurfaceProfile(screenMaterial).rows[3][2]!=2)
     throw std::runtime_error("Screen normal policy must retain its explicit typed mode");
 screenMaterial.nprDiffuse.radialLightingNormal=true;
 bool normalConflict=false;
 try{(void)packMaterialSurfaceProfile(screenMaterial);}catch(const std::exception&){normalConflict=true;}
 if(!normalConflict)throw std::runtime_error("Conflicting radial and screen normal sources must be rejected");
 auto projected=radialRim;
 projected["materials"][0]["extras"]["azureRenderMaterial"]["outlineSurface"]={
     {"schemaVersion",1},{"mode","view-scaled"},{"target","surface"},{"width",.5},{"minimumPixels",.5}};
 std::ofstream(root/"projected-surface.gltf")<<projected.dump();
 const auto projectedAsset=loadGltfAsset((root/"projected-surface.gltf").u8string());
 if(!projectedAsset.materials[0].outlineSurface.present||!projectedAsset.materials[0].outlineSurface.projectSurface)
     throw std::runtime_error("Projected transparent material must load its surface projection");
 auto invalidTarget=projected;
 invalidTarget["materials"][0]["extras"]["azureRenderMaterial"]["outlineSurface"]["target"]="unknown";
 std::ofstream(root/"invalid-projection-target.gltf")<<invalidTarget.dump();
 bool targetRejected=false;
 try{(void)loadGltfAsset((root/"invalid-projection-target.gltf").u8string());}catch(const std::exception&){targetRejected=true;}
 if(!targetRejected)throw std::runtime_error("Unknown projection target must be rejected");
 for(const std::string field:{"rimOrigin","lightingNormal","transparentHighlights","alphaMode"}) {
     auto bad=radialRim;
     auto& material=bad["materials"][0];
     auto& profile=material["extras"]["azureRenderMaterial"]["nprDiffuse"];
     if(field=="rimOrigin")profile.erase(field);
     else if(field=="lightingNormal")profile[field]="world";
     else if(field=="transparentHighlights")profile[field]=1;
     else material[field]="OPAQUE";
     std::ofstream(radialPath)<<bad.dump();
     bool denied=false;
     try{(void)loadGltfAsset(radialPath.u8string());}catch(const std::exception&){denied=true;}
     if(!denied)throw std::runtime_error("Invalid radial material accepted: "+field);
 }
 auto invalidEnum=rimFace;invalidEnum.nprDiffuse.rimResponse=static_cast<AssetMaterial::NprDiffuse::RimResponse>(3);
 bool enumRejected=false;try{(void)packMaterialSurfaceProfile(invalidEnum);}catch(const std::exception&){enumRejected=true;}
 if(!enumRejected)throw std::runtime_error("Unknown typed rim response must be rejected");
 for(bool missingNpr:{false,true}) {
     auto invalid=rimFace;
     if(missingNpr)invalid.nprDiffuse.present=false;
     else invalid.faceSdf.schemaVersion=1;
     bool denied=false;try{(void)packMaterialSurfaceProfile(invalid);}catch(const std::exception&){denied=true;}
     if(!denied)throw std::runtime_error("Programmatic face-masked surfaces must retain typed ownership");
 }
 for(const char* field:{"faceSdf","class","features"}) {
     auto bad=maskedRim;
     if(std::string(field)=="class")bad["materials"][0]["extras"]["azureRenderMaterial"][field]="generic";
     else if(std::string(field)=="features")bad["materials"][0]["extras"]["azureRenderMaterial"][field]=nlohmann::json::array();
     else bad["materials"][0]["extras"]["azureRenderMaterial"].erase(field);
     std::ofstream(root/"bad-masked-rim.gltf")<<bad.dump();bool denied=false;
     try{(void)loadGltfAsset((root/"bad-masked-rim.gltf").u8string());}catch(const std::exception&){denied=true;}
     if(!denied)throw std::runtime_error("Face-masked rim requires explicit face ownership");
 }
 if(f.faceSdf.pixels!=std::vector<std::uint8_t>(sdfPixels,sdfPixels+16)
     ||f.styleMaskPixels!=std::vector<std::uint8_t>(maskPixels,maskPixels+16)
     ||f.matcapPixels!=f.faceSdf.pixels||f.textureSettings[5].colorSpace!="linear"||!(f.materialFeatures&2048U))
     throw std::runtime_error("Dual face SDF must preserve independent RGBA and linear ramp samples");
 for(const char* key:{"texture","maskTexture","rampTexture"}) {
     auto bad=face;bad["materials"][0]["extras"]["azureRenderMaterial"]["faceSdf"][key]=-1;
     std::ofstream(root/"bad-face.gltf")<<bad.dump();bool denied=false;
     try{(void)loadGltfAsset((root/"bad-face.gltf").u8string());}catch(const std::exception&){denied=true;}
     if(!denied)throw std::runtime_error("Every dual face input requires a valid image");
 }
 for(const auto basis:nlohmann::json::array({{1,0,0,1,0,0,0,0,1},{2,0,0,0,1,0,0,0,1},{1,0,0}})) {
     auto bad=face;bad["materials"][0]["extras"]["azureRenderMaterial"]["faceSdf"]["headBasis"]=basis;
     std::ofstream(root/"bad-basis.gltf")<<bad.dump();bool denied=false;
     try{(void)loadGltfAsset((root/"bad-basis.gltf").u8string());}catch(const std::exception&){denied=true;}
     if(!denied)throw std::runtime_error("Face basis must contain three orthonormal axes");
 }
 auto conflicting=face;auto other=face["materials"][0];
 other["extras"]["azureRenderMaterial"]["faceSdf"]["headBasis"]={-1,0,0,0,1,0,0,0,1};conflicting["materials"].push_back(other);
 std::ofstream(root/"conflicting-face.gltf")<<conflicting.dump();bool frameRejected=false;
 try{(void)loadGltfAsset((root/"conflicting-face.gltf").u8string());}catch(const std::exception&){frameRejected=true;}
 if(!frameRejected)throw std::runtime_error("One shared mesh instance must declare a consistent face frame");
 auto legacy=face;auto& old=legacy["materials"][0]["extras"]["azureRenderMaterial"]["faceSdf"];
 old={{"schemaVersion",1},{"texture",sdf},{"texCoord",0},{"headNode","FaceHead"},{"channel","g"},{"maskChannel","a"},
     {"shadowOnLowValues",true},{"horizontalAxis","left-to-right"}};
 std::ofstream(root/"legacy-face.gltf")<<legacy.dump();const auto legacyFace=loadGltfAsset((root/"legacy-face.gltf").u8string());
 if(legacyFace.materials[0].faceSdf.pixels[0]!=96||legacyFace.materials[0].faceSdf.pixels[3]!=224
     ||(legacyFace.materials[0].materialFeatures&2048U))throw std::runtime_error("Face SDF v1 channel contract must remain available");
 std::filesystem::remove_all(root);return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';std::filesystem::remove_all(root);return 1;}}
