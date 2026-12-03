#include "SceneExchange.hpp"
#include "assets/GltfLoader.hpp"
#include "scene/TransformEditing.hpp"
#include "assets/AssetTransfer.hpp"
#include <cmath>
#include <fstream>
#include <deque>
#include <future>
#include <set>
namespace azurerender {
namespace {
void check(const std::function<bool()>& cancelled){if(cancelled&&cancelled())throw std::runtime_error("Scene import cancelled");}
std::string identity(const nlohmann::json& value,const char* field){auto id=value.at(field).get<std::string>();if(id.empty()||id.size()>128)throw std::invalid_argument("Invalid scene exchange identity");return id;}
std::array<float,3> vector(const nlohmann::json& value,const char* name,std::array<float,3> fallback){
 if(!value.contains(name))return fallback;const auto& source=value.at(name);if(!source.is_array()||source.size()!=3)throw std::invalid_argument("Transform vector requires three values");
 for(unsigned i=0;i<3;++i){fallback[i]=source.at(i).get<float>();if(!std::isfinite(fallback[i]))throw std::invalid_argument("Transform must be finite");}return fallback;
}
std::set<std::string> stringList(const nlohmann::json& options,const char* key) {
    std::set<std::string> result;
    if (!options.contains(key)) return result;
    const auto& list=options.at(key);
    if (!list.is_array()) throw std::invalid_argument(std::string(key)+" requires an array");
    for (const auto& item:list) {
        const auto id=item.get<std::string>();
        if (id.empty() || id.size()>128 || !result.insert(id).second)
            throw std::invalid_argument(std::string("Invalid or duplicate ")+key+" entry");
    }
    return result;
}

struct ModelTraits { bool rigid, selfContained; };
ModelTraits validateModel(const std::filesystem::path& file) {
    bool selfContained{};
    const auto model=loadGltfAsset(file.u8string(),selfContained);
    return {!model.hasSkin && !model.morphTargetCount && model.animations.empty(),selfContained};
}
SceneImportProposal readExchange(const std::filesystem::path& path,const std::function<bool()>& cancelled,
                                 bool validateModels,CollisionModelReviews* reviews){
 check(cancelled);if(std::filesystem::file_size(path)>16*1024*1024)throw std::invalid_argument("Scene exchange exceeds 16 MiB budget");
 const auto sourceFingerprint=assetTransferFingerprint(path,cancelled);
 std::ifstream input(path);nlohmann::json data;input>>data;
 if(data.at("schemaVersion")!=1)throw std::invalid_argument("Unsupported scene exchange schemaVersion");
 if(data.value("upAxis",std::string())!="Y")throw std::invalid_argument("Scene exchange requires Y up");
 const auto units=data.value("unitMeters",1.F);if(!std::isfinite(units)||units<=0||units>100000)throw std::invalid_argument("Invalid scene exchange units");
 SceneImportProposal result;result.source=std::filesystem::weakly_canonical(path);result.sourceId=identity(data,"id");result.scene.sceneId=result.sourceId;
 result.sourceFingerprints[result.source]=sourceFingerprint;
 if(!data.at("resources").is_array()||!data.at("nodes").is_array()||data.at("nodes").size()>100000||data.at("resources").size()>10000)throw std::invalid_argument("Scene exchange table budget exceeded");
 std::set<std::string> excluded,layers,roots,rigidResources,movingNodes;
 bool automatic=false,filterLayers=false,filterRoots=false;
 if (data.contains("collisionImport")) {
     const auto& policy=data.at("collisionImport");
     if (!policy.is_object()) throw std::invalid_argument("collisionImport requires an object");
     for (const auto& field:policy.items())
         if (field.key()!="mode" && field.key()!="excludeNodes" && field.key()!="includeLayers"
             && field.key()!="includeRoots" && field.key()!="coveredNodes")
             throw std::invalid_argument("Unknown collision import option: "+field.key());
     const auto mode=policy.at("mode").get<std::string>();
     if (mode!="none" && mode!="staticMesh") throw std::invalid_argument("Unknown collision import mode");
     automatic=mode=="staticMesh";
     excluded=stringList(policy,"excludeNodes");
     for (const auto& id:stringList(policy,"coveredNodes"))
         if (!excluded.insert(id).second) throw std::invalid_argument("Conflicting collision exclusions: "+id);
     roots=stringList(policy,"includeRoots");
     filterRoots=policy.contains("includeRoots");
     layers=stringList(policy,"includeLayers");
     filterLayers=policy.contains("includeLayers");
     result.collisionImport=policy;
 }
 std::set<std::string> resources,nodes,lights;
 struct PendingModel { std::string id; std::filesystem::path file; std::string fingerprint; std::future<ModelTraits> result; };
 std::deque<PendingModel> pending;
 const auto record=[&](const std::string& id,const std::filesystem::path& file,const std::string& fingerprint,ModelTraits traits){
     if(traits.rigid)rigidResources.insert(id);
     if(reviews && traits.selfContained)(*reviews)[file]={fingerprint,traits.rigid};
 };
 const auto finishFirst=[&]{
     auto& next=pending.front();
     record(next.id,next.file,next.fingerprint,next.result.get());
     pending.pop_front();
 };
 for(const auto& resource:data.at("resources")){
  check(cancelled);auto id=identity(resource,"id");if(!resources.insert(id).second)throw std::invalid_argument("Duplicate scene resource ID");
  const auto relative=std::filesystem::u8path(resource.at("path").get<std::string>());if(relative.empty()||relative.is_absolute())throw std::invalid_argument("Resource path must be package-relative");
  const auto resolved=std::filesystem::weakly_canonical(result.source.parent_path()/relative);const auto safe=resolved.lexically_relative(result.source.parent_path());
  if(safe.empty()||*safe.begin()==".."||!std::filesystem::is_regular_file(resolved))throw std::invalid_argument("Missing or escaping scene resource: "+relative.u8string());
  if(resolved.extension()!=".glb"&&resolved.extension()!=".gltf")throw std::invalid_argument("Scene mesh requires glTF resource");
  const auto bytes=std::filesystem::file_size(resolved);
  if(bytes>512ULL*1024*1024)throw std::invalid_argument("Scene mesh exceeds 512 MiB budget");
  const auto fingerprint=assetTransferFingerprint(resolved,cancelled);
  const auto [previous,inserted]=result.sourceFingerprints.emplace(resolved,fingerprint);
  if(!inserted && previous->second!=fingerprint)throw std::invalid_argument("Scene resource changed during parse");
  if (validateModels || automatic) {
      if(reviews && reviews->count(resolved) && reviews->at(resolved).fingerprint==fingerprint){
          if(reviews->at(resolved).rigid)rigidResources.insert(id);
      }else if(reviews && bytes<=8*1024*1024 && data.at("resources").size()>=4){
          if(pending.size()==4)finishFirst();
          pending.push_back({id,resolved,fingerprint,std::async(std::launch::async,validateModel,resolved)});
      }else{
          while(!pending.empty())finishFirst();
          record(id,resolved,fingerprint,validateModel(resolved));
      }
  }
  result.scene.resources.push_back({id,"gltf",resolved});
 }
 while(!pending.empty())finishFirst();
 for(const auto& entry:data.at("nodes")){
  check(cancelled);SceneNode node;node.id=identity(entry,"id");if(!nodes.insert(node.id).second)throw std::invalid_argument("Duplicate scene node ID");
  node.name=entry.value("name",node.id);node.parentId=entry.value("parent",std::string());node.resourceId=entry.value("meshRef",std::string());
  if(!node.resourceId.empty()&&!resources.count(node.resourceId))throw std::invalid_argument("Missing mesh reference: "+node.resourceId);
  node.visible=entry.value("visible",true)&&!node.resourceId.empty();node.materialSlots=entry.value("materialOverrides",std::map<std::string,std::string>{});
  const auto transform=entry.value("localTransform",nlohmann::json::object());if(!transform.is_object())throw std::invalid_argument("Local transform requires an object");node.translation=vector(transform,"translation",{0,0,0});node.rotation=vector(transform,"rotationDegrees",{0,0,0});node.scale=vector(transform,"scale",{1,1,1});
  if(transform.contains("matrix")){
   const auto& values=transform.at("matrix");if(!values.is_array()||values.size()!=16)throw std::invalid_argument("Matrix requires 16 column-major values");
   internal::Matrix4 matrix{};for(unsigned i=0;i<16;++i)matrix[i]=values.at(i).get<float>();
   try{const auto trs=scene::decomposeTrs(matrix);node.translation=trs.translation;node.rotation=trs.rotation;node.scale=trs.scale;}
   catch(const std::invalid_argument& error){throw std::invalid_argument("Scene node '"+node.id+"': "+error.what());}
  }
  for(auto& value:node.translation){value*=units;if(!std::isfinite(value))throw std::invalid_argument("Converted translation exceeds float range");}
  for(const auto value:node.scale)if(std::abs(value)<1e-7F)throw std::invalid_argument("Scene scale is singular");
  if(entry.contains("camera")){auto camera=entry.at("camera");camera["nearPlane"]=camera.value("nearPlane",.1F)*units;camera["farPlane"]=camera.value("farPlane",1000.F)*units;camera["orthographicHeight"]=camera.value("orthographicHeight",10.F)*units;result.components[node.id]["azure.camera"]={{"version",1},{"data",camera}};}
  const auto components=entry.value("components",nlohmann::json::object());
  const bool authored=components.contains("azure.rigid-body");
  if (authored) result.components[node.id]["azure.rigid-body"]=components.at("azure.rigid-body");
  if (automatic) {
      const auto layer=entry.value("layer",std::string{});
      const auto movingBody=authored && (components.at("azure.rigid-body").at("data").value("dynamic",false)
                                    || components.at("azure.rigid-body").at("data").value("kinematic",false));
      if (!entry.value("static",true) || movingBody || components.contains("azure.character")
          || components.contains("azure.animator") || (!node.resourceId.empty() && !rigidResources.count(node.resourceId)))
          movingNodes.insert(node.id);
      if (!authored && node.visible && !node.resourceId.empty() && !excluded.count(node.id)
          && (!filterLayers || layers.count(layer))) result.automaticMeshNodes.insert(node.id);
  }
  result.scene.nodes.push_back(std::move(node));
 }
 std::map<std::string,std::string> parents;for(const auto& node:result.scene.nodes)parents[node.id]=node.parentId;
 for (const auto& id:excluded)
     if (!nodes.count(id)) throw std::invalid_argument("Unknown excluded collision node: "+id);
 for (const auto& id:roots)
     if (!nodes.count(id)) throw std::invalid_argument("Unknown collision subtree: "+id);
 std::set<std::string> completed;
 for (const auto& node:result.scene.nodes) {
     std::vector<std::string> chain;
     std::set<std::string> visited;
     auto id=node.id;
     while (!id.empty() && !completed.count(id)) {
         check(cancelled);
         if (!parents.count(id)) throw std::invalid_argument("Missing scene parent: "+id);
         if (!visited.insert(id).second) throw std::invalid_argument("Cyclic scene parent chain");
         chain.push_back(id);
         id=parents.at(id);
     }
     bool moving=movingNodes.count(id)!=0;
     bool included=roots.count(id)!=0;
     for (auto it=chain.rbegin(); it!=chain.rend(); ++it) {
         included=included || roots.count(*it)!=0;
         if (included) roots.insert(*it);
         else if (filterRoots) result.automaticMeshNodes.erase(*it);
         moving=moving || movingNodes.count(*it);
         if (moving) {
             movingNodes.insert(*it);
             result.automaticMeshNodes.erase(*it);
         }
         completed.insert(*it);
     }
 }
 for(const auto& entry:data.value("lights",nlohmann::json::array())){
  check(cancelled);SceneLight light;light.id=identity(entry,"id");light.nodeId=entry.at("node").get<std::string>();if(!lights.insert(light.id).second||!nodes.count(light.nodeId))throw std::invalid_argument("Invalid scene light identity");
  const auto kind=entry.value("type",std::string("point"));
  if(kind!="point"&&kind!="spot"&&kind!="directional"){result.diagnostics.push_back({{"code","UnsupportedLight"},{"source",light.id},{"message","Unsupported light shape"}});continue;}
  light.shape=entry.value("shape",LightShape{});light.shape.type=kind=="directional"?LightKind::Directional:kind=="spot"?LightKind::Spot:LightKind::Point;light.shape.validate();
  light.color=vector(entry,"color",{1,1,1});light.intensity=entry.value("intensity",1.F);light.radius=entry.value("radius",5.F)*units;light.enabled=entry.value("enabled",true);
  if(!std::isfinite(light.intensity)||light.intensity<0||!std::isfinite(light.radius)||light.radius<=0)throw std::invalid_argument("Invalid scene light range");result.scene.lights.push_back(light);
 }
 for(const auto& loss:data.value("losses",nlohmann::json::array()))result.diagnostics.push_back(loss);
 check(cancelled);if(assetTransferFingerprint(path,cancelled)!=sourceFingerprint)throw std::invalid_argument("Scene exchange changed during parse");return result;
}
}
SceneImportProposal readSceneExchange(const std::filesystem::path& path,const std::function<bool()>& cancelled,bool validateModels){
    return readExchange(path,cancelled,validateModels,nullptr);
}
SceneImportProposal readCollisionExchange(const std::filesystem::path& path,CollisionModelReviews& reviews){
    return readExchange(path,{},true,&reviews);
}
}
