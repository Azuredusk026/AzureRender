#include "assets/GltfLoader.hpp"
#include "assets/MaterialData.hpp"
#include "assets/MaterialGraph.hpp"
#include "assets/MaterialPixelStorage.hpp"
#include "assets/SceneMaterialCache.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "resources/ResourceLocator.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <stb_image_write.h>
#include <chrono>
#include <fstream>
#include <iostream>
using namespace azurerender;
using Json=nlohmann::json;
int main(){
    const auto root=std::filesystem::temp_directory_path()/("azure-coverage-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try{
        std::filesystem::create_directories(root);
        Json source;std::ifstream(ResourceLocator().publicAsset("test_model.gltf"))>>source;
        const unsigned char pixels[]={0,64,128,255,255,64,128,0};
        if(!stbi_write_png((root/"coverage.png").string().c_str(),2,1,4,pixels,8))throw std::runtime_error("Cannot write coverage fixture");
        const auto image=source["images"].size();source["images"].push_back({{"uri","coverage.png"}});
        const auto texture=source["textures"].size();source["textures"].push_back({{"source",image}});
        auto& mat=source["materials"][0];mat["alphaMode"]="MASK";mat["name"]="IndependentCoverage";
        mat["pbrMetallicRoughness"].erase("metallicRoughnessTexture");
        mat["extras"]["azureRenderMaterial"]={{"schemaVersion",2},{"class","generic"},{"features",Json::array()},
            {"coverageTexture",{{"schemaVersion",1},{"texture",texture}}}};
        const auto load=[&](const Json& value){std::ofstream(root/"test.gltf")<<value.dump();return loadGltfAsset((root/"test.gltf").string()).materials[0];};
        const auto require=[](bool yes,const char* text){if(!yes)throw std::runtime_error(text);};
        const auto red=load(source);
        require(red.metallicRoughnessWidth==2&&red.metallicRoughnessHeight==1
            &&red.metallicRoughnessPixels[3]==0&&red.metallicRoughnessPixels[7]==255,"Coverage must keep independent image size and copy red into alpha");
        require(red.coverageTexture.present&&(red.materialFeatures&MaterialFeatureIndependentCoverage),"Typed coverage and feature ownership must agree");
        require(red.metallicRoughnessPixels[0]==255&&red.metallicRoughnessPixels[4]==255,"Coverage RGB must keep neutral physical AO");
        auto defaultSource=source;defaultSource["materials"][0]["extras"]["azureRenderMaterial"].erase("coverageTexture");
        const auto defaultMaterial=load(defaultSource);
        require(!defaultMaterial.coverageTexture.present&&packMaterialSurfaceProfile(defaultMaterial).rows==packMaterialSurfaceProfile(red).rows,
            "Independent coverage must not alter the packed surface profile");
        require(defaultMaterial.baseColorPixels==red.baseColorPixels,"Coverage must preserve base RGBA independently");
        for(unsigned pixel=0;pixel<2;++pixel)for(unsigned channel=0;channel<3;++channel)
            require(red.metallicRoughnessPixels[pixel*4+channel]==defaultMaterial.metallicRoughnessPixels[channel],"Physical factors must equal the texture-free default");
        auto alpha=source;alpha["materials"][0]["extras"]["azureRenderMaterial"]["coverageTexture"]["channel"]="alpha";
        const auto alphaMaterial=load(alpha);
        require(alphaMaterial.metallicRoughnessPixels[3]==255&&alphaMaterial.metallicRoughnessPixels[7]==0,"Coverage alpha selection must preserve original values");
        for(const auto& invalid:Json::array({nullptr,true,Json::object(),{{"schemaVersion",1.0},{"texture",texture}},
            {{"schemaVersion",2},{"texture",texture}},{{"schemaVersion",1},{"texture",-1}},
            {{"schemaVersion",1},{"texture",texture+100}},{{"schemaVersion",1},{"texture",texture},{"channel","green"}},
            {{"schemaVersion",1},{"texture",texture},{"channel",false}},{{"schemaVersion",1},{"texture",texture},{"extra",0}}})){
            auto value=source;value["materials"][0]["extras"]["azureRenderMaterial"]["coverageTexture"]=invalid;
            bool rejected=false;try{(void)load(value);}catch(const std::exception& error){rejected=std::string(error.what()).find("coverageTexture")!=std::string::npos;}
            require(rejected,"Invalid coverage input must identify coverageTexture");
        }
        for(const auto* mode:{"OPAQUE","BLEND"}){
            auto value=source;value["materials"][0]["alphaMode"]=mode;bool rejected=false;
            try{(void)load(value);}catch(const std::exception&){rejected=true;}require(rejected,"Coverage requires MASK");
        }
        for(const auto* category:{"generic","fabric","hair"}){
            auto value=source;value["materials"][0]["extras"]["azureRenderMaterial"]["class"]=category;(void)load(value);
        }
        auto conflict=source;conflict["materials"][0]["pbrMetallicRoughness"]["metallicRoughnessTexture"]={{"index",texture}};
        bool rejected=false;try{(void)load(conflict);}catch(const std::exception&){rejected=true;}require(rejected,"Coverage and physical parameter images must reject shared slot ownership");
        for(const auto* category:{"skin","face","eye","metal","overlay"}){
            auto value=source;value["materials"][0]["extras"]["azureRenderMaterial"]["class"]=category;bool failed=false;
            try{(void)load(value);}catch(const std::exception&){failed=true;}require(failed,"Unsupported coverage owners must fail");
        }
        auto old=source;old["materials"][0]["extras"]["azureRenderMaterial"]["schemaVersion"]=1;
        rejected=false;try{(void)load(old);}catch(const std::exception&){rejected=true;}require(rejected,"Explicit coverage requires profile two");
        auto typed=red;typed.materialFeatures&=~MaterialFeatureIndependentCoverage;
        rejected=false;try{(void)packMaterialSurfaceProfile(typed);}catch(const std::exception&){rejected=true;}require(rejected,"Direct profile construction must validate feature ownership");
        typed=red;typed.specularInput.source=AssetMaterial::SpecularInput::Source::MetallicRoughnessAlpha;
        rejected=false;try{(void)packMaterialSurfaceProfile(typed);}catch(const std::exception&){rejected=true;}require(rejected,"Direct specular alpha ownership must reject coverage conflicts");
        typed=red;typed.nprDiffuse.baseAo=AssetMaterial::NprDiffuse::BaseAo::MetallicRoughnessRed;
        rejected=false;try{(void)packMaterialSurfaceProfile(typed);}catch(const std::exception&){rejected=true;}require(rejected,"NPR AO ownership must reject coverage conflicts");
        Json profileSurface={{"asset",{{"version","2.0"}}},{"materials",Json::array({source["materials"][0]})},
            {"textures",Json::array({{{"source",0}}})}};
        profileSurface["materials"][0]["pbrMetallicRoughness"].erase("baseColorTexture");
        profileSurface["materials"][0].erase("normalTexture");profileSurface["materials"][0].erase("occlusionTexture");profileSurface["materials"][0].erase("emissiveTexture");
        profileSurface["materials"][0]["extras"]["azureRenderMaterial"]["coverageTexture"]["texture"]=0;
        Json document={{"schemaVersion",3},{"typeId","azure.profile"},{"parameters",Json::object()},
            {"textures",{{"0",{{"asset","00000000-0000-4000-8000-000000000001"},{"usage","linear"}}}}},{"surface",profileSurface}};
        const auto data=MaterialData::parse(document);require(data.encode()==document&&MaterialGraph::fromMaterial(data).compile().encode()==document,"Complete documents and graph saving must preserve independent coverage");
        const auto interpreted=data.interpret([&](const auto&){return root/"coverage.png";});
        require(interpreted.coverageTexture.present&&interpreted.metallicRoughnessPixels[7]==255,"Complete profile interpretation must consume coverage pixels");
        auto scalar=MaterialData::parse({{"schemaVersion",2},{"mode","parameters"},{"typeId","azure.pbr"},{"parameters",{{"roughness",.5}}},{"textures",Json::object()}});
        const auto overridden=scalar.interpret([](const auto&){return std::filesystem::path();},&red);
        require(overridden.coverageTexture.present&&overridden.metallicRoughnessPixels[3]==0&&overridden.metallicRoughnessPixels[7]==255,"Scalar overrides must preserve coverage alpha");
        scalar.textures["metallicRoughness"]={{"asset","00000000-0000-4000-8000-000000000002"},{"usage","roughness"}};
        rejected=false;try{(void)scalar.interpret([&](const auto&){return root/"coverage.png";},&red);}catch(const std::exception& error){rejected=std::string(error.what()).find("coverageTexture")!=std::string::npos;}
        require(rejected,"Parameter texture overrides must enforce coverage ownership");
        // An authored 4x4/2x2/1x1 DDS chain has distinct coverage at each level.
        std::vector<unsigned char> dds(148,0);const auto word=[&](unsigned offset,unsigned value){for(unsigned byte=0;byte<4;++byte)dds[offset+byte]=static_cast<unsigned char>(value>>(byte*8));};
        word(0,0x20534444);word(4,124);word(8,0x2100f);word(12,4);word(16,4);word(20,16);word(28,3);
        word(76,32);word(80,4);word(84,0x30315844);word(108,0x401008);word(128,28);word(132,3);word(140,1);
        for(unsigned level=0;level<3;++level)for(unsigned pixel=0;pixel<(16U>>(level*2));++pixel){dds.push_back(static_cast<unsigned char>(50+level*80));dds.push_back(10);dds.push_back(20);dds.push_back(255);}
        {std::ofstream out(root/"coverage.dds",std::ios::binary);out.write(reinterpret_cast<const char*>(dds.data()),dds.size());}
        auto mipSource=source;mipSource["images"][image]["uri"]="coverage.dds";
        const auto mipMaterial=load(mipSource);
        require(mipMaterial.authoredMipLevels[2]==3&&mipMaterial.metallicRoughnessWidth==4&&mipMaterial.metallicRoughnessPixels.size()==84,"Coverage must keep authored dimensions and all levels");
        require(mipMaterial.metallicRoughnessPixels[3]==50&&mipMaterial.metallicRoughnessPixels[67]==130&&mipMaterial.metallicRoughnessPixels[83]==210,"Selected coverage channel must be converted at every authored level");
        std::ofstream(root/"coverage.dds.azmeta")<<Json{{"schemaVersion",1},{"id","00000000-0000-4000-8000-000000000001"},{"settings",{{"texture",{{"filter","linear"},{"mipFilter","nearest"},{"anisotropy",1},{"mipBias",-1}}}}}};
        const auto sampled=load(mipSource);require(sampled.textureSettings[2].mipBias==-1&&sampled.textureSettings[2].sampler(3,16).maxLod==2
            &&sampled.textureSettings[2].mipFilter==TextureImportSettings::MipFilter::Nearest,"Coverage must use its own sampler and mip range");
        auto ellipse=mipSource;auto& ellipseProfile=ellipse["materials"][0]["extras"]["azureRenderMaterial"];
        ellipseProfile["features"]={"mirrored-coarse-uv"};ellipseProfile["coverageTexture"]["schemaVersion"]=2;ellipseProfile["coverageTexture"]["lodPolicy"]="ellipse-major";
        const auto prepared=load(ellipse);
        require(prepared.coverageTexture.lodPolicy==MaterialCoverageTexture::LodPolicy::EllipseMajor
            &&(prepared.materialFeatures&MaterialFeatureEllipseMajorCoverage)!=0,"Explicit coverage must retain its typed LOD policy");
        require(prepared.metallicRoughnessPixels==sampled.metallicRoughnessPixels&&prepared.textureSettings[2].mipBias==-1,"Explicit coverage must preserve every mip and the authored bias");
        require(sampled.coverageTexture.lodPolicy==MaterialCoverageTexture::LodPolicy::Device,"Version one coverage must retain device LOD");
        for(int invalid=0;invalid<3;++invalid){auto value=ellipse;auto& profile=value["materials"][0]["extras"]["azureRenderMaterial"];
            if(invalid==0)profile["features"]=Json::array();if(invalid==1)profile["coverageTexture"]["lodPolicy"]="unknown";if(invalid==2)profile["coverageTexture"]["schemaVersion"]=1;
            bool failed=false;try{(void)load(value);}catch(const std::exception&){failed=true;}require(failed,"Invalid explicit coverage mode must be rejected");}
        for(int invalid=0;invalid<5;++invalid){
            auto value=prepared;auto& settings=value.textureSettings[2];
            if(invalid==0)settings.filter="nearest";
            if(invalid==1)settings.magFilter=TextureImportSettings::MagFilter::Nearest;
            if(invalid==2)settings.mipFilter=TextureImportSettings::MipFilter::Linear;
            if(invalid==3)settings.anisotropy=2;
            if(invalid==4)settings.mipPolicy="none";
            bool failed=false;try{(void)packMaterialSurfaceProfile(value);}catch(const std::invalid_argument&){failed=true;}
            require(failed,"Ellipse coverage must reject incompatible sampler settings");
        }
        auto ellipseDocument=document;
        ellipseDocument["surface"]["materials"][0]["extras"]["azureRenderMaterial"]=ellipseProfile;
        ellipseDocument["surface"]["materials"][0]["extras"]["azureRenderMaterial"]["coverageTexture"]["texture"]=0;
        const auto ellipseData=MaterialData::parse(ellipseDocument);
        require(MaterialGraph::fromMaterial(ellipseData).compile().encode()==ellipseDocument
            &&ellipseData.interpret([&](const auto&){return root/"coverage.dds";}).coverageTexture.lodPolicy==MaterialCoverageTexture::LodPolicy::EllipseMajor,
            "Complete documents must preserve and interpret the coverage LOD policy");
        ImmutableBytePool pool;
        SceneMaterialCache cache(pool);
        std::ofstream(root/"profile.azurematerial")<<document;
        MaterialBinding shared;
        shared.path=(root/"profile.azurematerial").string();
        shared.textures["00000000-0000-4000-8000-000000000001"]=(root/"coverage.png").string();
        auto bind=[&](const std::string& slot,SceneMaterialCache& scope){
            LoadedAsset target;
            target.materials={red};
            target.materials[0].slotId=slot;
            target.materials[0].name=slot;
            applyMaterialBindings(target,{{slot,shared}},&scope);
            return target.materials.front();
        };
        auto first=bind("one",cache);
        first.metallicRoughnessPixels.at(7)=0;
        const auto second=bind("two",cache);
        require(cache.hits==1 && second.slotId=="two" && second.name=="two"
            && second.metallicRoughnessPixels==interpreted.metallicRoughnessPixels,
            "Repeated profiles must preserve slot identity and independent mutable pixels");
        shared.fingerprint="changed";
        bind("three",cache);
        require(cache.hits==1 && cache.profiles.size()==2,"A changed binding must decode its own profile");
        SceneMaterialCache reload(pool);
        bind("four",reload);
        require(reload.hits==0,"A new scene snapshot must reload profiles");
        SceneMaterialCache predecoded(pool);
        auto preparedMesh = std::make_shared<LoadedAsset>();
        preparedMesh->materials = {red};
        preparedMesh->materials.front().slotId = "coverage-slot";
        std::vector<std::string> paths{"mesh"};
        PreparedSceneMeshes preparedViews{{paths.front(), preparedMesh}};
        std::vector<std::map<std::string, MaterialBinding>> bindings(1);
        constexpr int profileCount = 35;
        for (int i = 0; i < profileCount; ++i) {
            auto copy = shared;
            copy.path = (root / ("parallel-" + std::to_string(i) + ".azurematerial")).string();
            std::ofstream(copy.path) << document;
            bindings.front().emplace(std::to_string(i), copy);
        }
        bindings.front()["duplicate"] = bindings.front().at("1");
        bindings.front()["missing"].path = (root / "absent.azurematerial").string();
        require(predecodeMaterialProfiles(predecoded, paths, bindings, preparedViews)==profileCount
                && predecoded.profiles.size()==profileCount,
            "Decode each distinct valid profile across batches and leave failed slots for serial application");
        require(predecodeMaterialProfiles(predecoded, paths, bindings, preparedViews)==0,
            "Cached profiles must not be decoded again");
        LoadedAsset output = *preparedMesh;
        applyMaterialBindings(output, {{"coverage-slot", bindings.front().at("1")}}, &predecoded);
        require(predecoded.hits==1 && output.materials.front().slotId=="coverage-slot"
                && output.materials.front().metallicRoughnessPixels==interpreted.metallicRoughnessPixels,
            "Speculative profiles preserve slot identity and serial material output");
        {
            auto changed = bindings;
            auto& damaged = changed.front().at("2");
            std::ofstream(damaged.path) << "{ invalid";
            damaged.fingerprint += "-broken";
            SceneMaterialCache pending(pool);
            require(predecodeMaterialProfiles(pending, paths, changed, preparedViews)==profileCount-1,
                    "A damaged profile must remain available for serial diagnostics");
            std::ofstream(damaged.path) << document;
            damaged.fingerprint += "-recovered";
            // Keep the retry above the three-job speculative threshold.
            changed.front().at("3").fingerprint += "-updated";
            changed.front().at("4").fingerprint += "-updated";
            require(predecodeMaterialProfiles(pending, paths, changed, preparedViews)==3
                    && pending.profiles.size()==profileCount+2,
                    "Repaired and invalidated profiles must decode under their new fingerprints");
            LoadedAsset recovered = *preparedMesh;
            applyMaterialBindings(recovered, {{"coverage-slot", damaged}}, &pending);
            require(pending.hits==1
                    && recovered.materials.front().metallicRoughnessPixels==interpreted.metallicRoughnessPixels,
                    "Repaired pixels must match direct interpretation");
        }
        // A full PBR replacement is independent of its destination. A patch is not.
        const auto imageId = "00000000-0000-4000-8000-000000000001";
        std::vector<unsigned char> tiled(128 * 128 * 4);
        for (std::size_t i = 0; i < tiled.size(); ++i) tiled[i] = static_cast<unsigned char>(i % 251);
        const auto tiledPath = root / "albedo.png";
        require(stbi_write_png(tiledPath.string().c_str(),128,128,4,tiled.data(),512)!=0,
            "Write an image large enough to use immutable pixel storage");
        auto full = MaterialData::defaults("azure.pbr");
        full.textures["albedo"] = {{"asset", imageId}, {"usage", "albedo"}};
        MaterialBinding pbr;
        pbr.path = (root / "full.azurematerial").string();
        pbr.textures[imageId] = tiledPath.string();
        std::ofstream(pbr.path) << full.encode();
        MaterialBinding patch;
        patch.path = (root / "patch.azurematerial").string();
        std::ofstream(patch.path) << Json{{"schemaVersion",2},{"mode","parameters"},
            {"typeId","azure.pbr"},{"parameters",{{"roughness",.5}}},{"textures",Json::object()}};
        MaterialBinding missing;
        missing.path = (root / "missing-first.azurematerial").string();
        SceneMaterialCache materials(pool);
        bindings.front() = {{"a",missing},{"b",patch},{"c",pbr},{"d",pbr}};
        require(predecodeMaterialProfiles(materials,paths,bindings,preparedViews)==1
                && materials.profiles.size()==1, "Only full PBR replacements can be predecoded");
        const auto apply = [&](const MaterialBinding& input, SceneMaterialCache* scope,
                               const std::string& name, unsigned char channel) {
            LoadedAsset target;
            auto& slot = target.materials.emplace_back();
            slot.slotId = name;
            slot.name = name;
            slot.baseColorPixels = {channel, 0, 0, 255};
            slot.baseColorWidth = slot.baseColorHeight = 1;
            applyMaterialBindings(target, {{name,input}}, scope);
            restoreMaterialPixels(target.materials.front());
            return target.materials.front();
        };
        const auto direct = apply(pbr,nullptr,"original",10);
        auto mainView = apply(pbr,&materials,"first",20);
        require(mainView.baseColorPixels==direct.baseColorPixels && mainView.baseColorPixels.size()==tiled.size(),
            "Parallel PBR preparation must preserve every base color byte");
        mainView.baseColorPixels.front() ^= 255;
        const auto secondView = apply(pbr,&materials,"second",30);
        require(secondView.baseColorPixels==direct.baseColorPixels && secondView.name=="second"
                && secondView.slotId=="second" && materials.hits==2, "Views retain independent slot and pixel ownership");
        const auto patchOne = apply(patch,&materials,"first",42);
        const auto patchTwo = apply(patch,&materials,"second",67);
        require(patchOne.baseColorPixels.at(0)==42 && patchTwo.baseColorPixels.at(0)==67
                && materials.profiles.size()==1 && materials.hits==2, "PBR patches must inherit their own source pixels");
        SceneMaterialCache serial(pool);
        apply(pbr,&serial,"one",0);
        require(apply(pbr,&serial,"two",1).baseColorPixels==direct.baseColorPixels && serial.hits==1,
            "Serial preparation must follow the same eligibility rule");
        rejected=false;
        try { (void)apply(missing,&materials,"a",0); }
        catch (const std::exception& error) { rejected=std::string(error.what()).find("missing-first")!=std::string::npos; }
        require(rejected, "Speculative failures retain the original serial diagnostic");
        auto plain=MaterialData::defaults("azure.pbr");std::ofstream(root/"replacement.azurematerial")<<plain.encode();
        LoadedAsset replaced;replaced.materials={red};replaced.materials[0].slotId="coverage-slot";
        MaterialBinding binding;binding.path=(root/"replacement.azurematerial").string();
        std::size_t firstMessage=0;
        RuntimeDiagnostics::instance().visitMessages([&](const auto& messages){firstMessage=messages.size();});
        applyMaterialBindings(replaced,{{"coverage-slot",binding}});
        RuntimeDiagnostics::instance().visitMessages([&](const auto& messages){
            require(messages.size()>firstMessage&&messages.back().find("coverageTexture")!=std::string::npos,
                "Full replacement must name discarded coverage ownership");
        });
        std::filesystem::remove_all(root);std::cout<<"Independent coverage image size, channels, version and ownership passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';std::filesystem::remove_all(root);return 1;}
}
