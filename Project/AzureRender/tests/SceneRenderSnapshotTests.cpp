#include "runtime/SceneDocument.hpp"
#include "assets/MaterialPixelStorage.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/SceneMaterialCache.hpp"
#include "runtime/Level.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}

void bakedProject(const char* file) {
    const auto project = Project::load(std::filesystem::u8path(file));
    AssetDatabase assets(project);
    assets.refresh();
    const auto level = Level::load(assets.resolveReference(project.startupScene), assets);
    const auto scene = level.scene.renderDescription();
    ImmutableBytePool pool;
    SceneMaterialCache cache(pool);
    std::size_t bakedSlots = 0, bakedPrimitives = 0;
    for (const auto& resource : scene.resources) {
        const auto path = std::filesystem::u8path(resource.path);
        if (resource.materials.empty() || path.extension() != ".gltf") continue;
        std::ifstream input(path);
        const auto gltf = nlohmann::json::parse(input);
        if (!gltf.contains("materials")) continue;
        const auto& materials = gltf["materials"];
        if (std::none_of(materials.begin(), materials.end(), [](const auto& m) {
            return m.contains("extras") && m["extras"].contains("azureLightmap");
        })) continue;
        const auto source = loadGltfAsset(resource.path);
        const auto slots = materialSlotIds(source);
        // Exercise both a cold load and shared replacement profiles. Keep
        // immutable image storage active even for a tiny synthetic atlas.
        for (int pass = 0; pass < 2; ++pass) {
            auto mesh = source;
            if (pass) for (auto& m : mesh.materials) prepareMaterialPixels(m, pool, 1);
            applyMaterialBindings(mesh, resource.materials, &cache);
            for (std::size_t i = 0; i < materials.size(); ++i) {
                const auto& authored = materials[i];
                if (!authored.contains("extras") || !authored["extras"].contains("azureLightmap")) continue;
                const auto& map = authored["extras"]["azureLightmap"];
                const auto st = map.value("scaleOffset", std::array<float,4>{1,1,0,0});
                const auto intensity = map.value("intensity", 1.F);
                auto& material = mesh.materials.at(i);
                require(material.lightmap && material.lightmap->scaleOffset == st &&
                        material.lightmap->intensity == intensity &&
                        packMaterialSurfaceProfile(material).rows[22][1] == -1.F - intensity,
                        "Material binding lost the authored atlas transform or intensity");
                restoreMaterialPixel(material, AssetMaterial::PixelKind::StyleMask);
                const auto& original = source.materials.at(i);
                require(!material.styleMaskPixels.empty() && material.styleMaskPixels == original.styleMaskPixels &&
                        material.styleMaskWidth == original.styleMaskWidth && material.styleMaskHeight == original.styleMaskHeight,
                        "Shared replacement changed the mesh-owned atlas");
                if (pass || !resource.materials.count(slots.at(i))) continue;
                ++bakedSlots;
                for (const auto& primitive : mesh.primitives) {
                    if (primitive.materialIndex != i) continue;
                    require(primitive.hasTexcoord1 && primitive.indexCount && mesh.texcoord1.size() == mesh.vertices.size(),
                            "Missing UV1 on a material instance");
                    ++bakedPrimitives;
                }
            }
        }
    }
    require(bakedSlots && bakedPrimitives, "Expected a rendered atlas with a material UUID override");
    require(cache.profiles.empty() || cache.hits, "Expected a shared material cache hit");
    std::cout << "bakedSlots=" << bakedSlots << " primitives=" << bakedPrimitives << " cacheHits=" << cache.hits << '\n';
}

SceneNode node(std::string id,bool overrideMaterial,const char* document="red.azurematerial"){
    SceneNode result;result.id=std::move(id);result.resourceId="mesh";
    if(overrideMaterial){result.materialSlots["surface"]="material-id";result.resolvedMaterials["surface"]={document,"fingerprint",{}};}
    return result;
}
}
int main(int argc, char** argv){try{
    if (argc == 3 && std::string(argv[1]) == "--baked-project") bakedProject(argv[2]);
    else require(argc == 1, "Expected --baked-project <project.azureproject>");
    SceneDocument document;document.resources={{"mesh","model","C:/models/model.glb"}};
    document.nodes={node("first",true)};
    auto snapshot=document.renderDescription();
    require(snapshot.resources.size()==1,"A fully overridden mesh must have one consumed resource, without an unused base copy");
    require(snapshot.resources[0].id==snapshot.nodes[0].resourceId&&!snapshot.resources[0].materials.empty(),"The consumed resource must retain its material binding and node identity");
    require(document.resources.size()==1&&document.resources[0].id=="mesh"&&document.nodes[0].resourceId=="mesh","Snapshot preparation must preserve the source document");
    document.nodes.push_back(node("same",true));snapshot=document.renderDescription();
    require(snapshot.resources.size()==2&&scene::ResourceLayout(snapshot).paths.size()==1,"Identical overridden nodes must retain aliases while sharing their mesh layout");
    document.nodes[1]=node("different",true,"blue.azurematerial");snapshot=document.renderDescription();
    require(snapshot.resources.size()==2&&scene::ResourceLayout(snapshot).paths.size()==2,"Different material bindings must retain distinct mesh variants");
    document.nodes.push_back(node("ordinary",false));snapshot=document.renderDescription();
    require(snapshot.resources.size()==3&&snapshot.resources[0].id=="mesh","An ordinary instance must retain the base resource and stable ordering");
    document.nodes.back().visible=false;snapshot=document.renderDescription();
    require(snapshot.resources.size()==3,"Invisible ordinary instances must retain their resource for visibility changes");
    document.nodes={node("ordinary",false)};document.resources.push_back({"reserved","model","C:/models/reserved.glb"});
    snapshot=document.renderDescription();require(snapshot.resources.size()==2&&snapshot.resources[0].id=="mesh"&&snapshot.resources[1].id=="reserved","Documents without material variants retain their declared resource layout");
    document.nodes={node("overridden",true)};snapshot=document.renderDescription();
    require(snapshot.resources.size()==2&&snapshot.resources[0].path=="C:/models/model.glb"&&snapshot.resources[1].id=="reserved","The first consumed variant retains model ordering while unrelated resources retain their declared state");
    document.nodes[0].resolvedMaterials.clear();bool rejected=false;
    try{static_cast<void>(document.renderDescription());}catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"Unresolved material bindings must reject before producing a snapshot");
    SceneDocument several;several.resources={{"mesh","model","C:/models/model.glb"},{"second","model","C:/models/second.glb"}};
    several.nodes={node("first",true),node("second-node",true)};several.nodes[1].resourceId="second";
    snapshot=several.renderDescription();
    require(snapshot.resources.size()==2&&snapshot.resources[0].path=="C:/models/model.glb"&&snapshot.resources[1].path=="C:/models/second.glb","Multiple fully overridden models preserve their source geometry order");
    SceneDocument ambiguous;ambiguous.resources={{"mesh","model","C:/models/model.glb"},{"mesh::materials::first","model","C:/models/authored.glb"}};
    ambiguous.nodes={node("first",true)};rejected=false;
    try{static_cast<void>(ambiguous.renderDescription());}catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"Generated material identities must reject collisions with authored resources");
    std::cout<<"Material variant ownership, aliasing and source-document isolation passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
