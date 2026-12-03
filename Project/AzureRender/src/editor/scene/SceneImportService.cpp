#include "SceneImportService.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#include "assets/AssetTransfer.hpp"
#include "assets/geometry/SurfaceCoverage.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>
#include <atomic>
#include <future>
#include <set>
namespace azurerender {
namespace {
using Json=nlohmann::json;
std::string portable(const EditorContext& context,const std::filesystem::path& path){
 const auto resolved=std::filesystem::weakly_canonical(path);
 for(const auto& [name,mount]:context.project().mounts){const auto relative=resolved.lexically_relative(std::filesystem::weakly_canonical(mount));if(!relative.empty()&&*relative.begin()!="..")return name+":/"+relative.generic_u8string();}
 throw EditRejection("Place the complete scene exchange package inside a project asset mount before import");
}
Json nodeTable(const Json& document){auto table=Json::object();for(const auto& node:document.at("nodes"))table[node.at("id").get<std::string>()]=node;return table;}
Json inspectCoverage(EditorContext& context,const Json& args) {
    if (!context.isProject()) throw EditRejection("Mesh coverage requires an open project");
    const auto level=context.levelDocument();
    const auto& nodes=context.scene().nodes;
    std::size_t cycles=0;
    auto worlds=scene::resolveNodeWorldTransforms(context.scene().renderDescription(),&cycles);
    if(cycles) throw EditRejection("Cannot inspect cyclic mesh placement");
    std::map<std::string,std::size_t> indices;
    for(std::size_t i=0;i<nodes.size();++i)indices.emplace(nodes[i].id,i);
    auto documents=nodeTable(level);
    std::map<std::string,std::string> resources;
    for(const auto& r:level.at("resources"))resources.emplace(r.at("id").get<std::string>(),r.at("asset").get<std::string>());
    const auto resolver=collisionMeshAssets(context.assets());
    std::map<std::string,CollisionMesh> models;
    std::size_t faces=0;
    auto collect=[&](const Json& ids,bool body) {
        if(ids.size()>256)throw EditRejection("Mesh coverage selection exceeds 256 nodes");
        std::set<std::string> unique;
        std::vector<SurfaceMesh> meshes;
        for(const auto& value:ids){
            const auto id=value.get<std::string>();
            if(!indices.count(id) || !unique.insert(id).second)throw EditRejection("Unknown or repeated mesh coverage node: "+id);
            const auto i=indices.at(id);
            std::string asset;
            if(body){
                const auto& parts=documents.at(id).at("components");
                if(!parts.contains("azure.rigid-body"))throw EditRejection("Reference lacks a mesh collider: "+id);
                const auto& rigid=parts.at("azure.rigid-body").at("data");
                if(rigid.value("shape",std::string{})!="mesh" || rigid.value("dynamic",false) || rigid.value("kinematic",false) || rigid.value("trigger",false))
                    throw EditRejection("Reference requires a static blocking mesh: "+id);
                asset=rigid.at("mesh");
            }else{
                if(!resources.count(nodes[i].resourceId))throw EditRejection("Candidate lacks a visual model: "+id);
                asset=resources.at(nodes[i].resourceId);
            }
            if(!models.count(asset)){
                if(std::filesystem::file_size(context.assets().resolveReference(asset))>32*1024*1024)
                    throw EditRejection("Mesh coverage model exceeds 32 MiB: "+asset);
                models.emplace(asset,resolver(asset));
            }
            const auto& local=models.at(asset);
            faces+=local.size();
            if(faces>200000)throw EditRejection("Mesh coverage exceeds 200000 input triangles");
            SurfaceMesh mesh{id,asset,{}};
            mesh.faces.reserve(local.size());
            const auto& matrix=worlds.at(i);
            for(const auto& tri:local){
                SurfaceTriangle placed;
                for(int j=0;j<3;++j)for(int axis=0;axis<3;++axis){
                    double x=matrix[12+axis];
                    for(int k=0;k<3;++k)x+=static_cast<double>(matrix[4*k+axis])*tri[j][k];
                    placed[j][axis]=x;
                }
                mesh.faces.push_back(placed);
            }
            meshes.push_back(std::move(mesh));
        }
        return meshes;
    };
    auto candidates=collect(args.at("nodes"),false);
    auto refs=collect(args.at("references"),true);
    if(candidates.empty())throw EditRejection("Select at least one visual mesh");
    return measureSurfaceCoverage(candidates,refs,args.value("planeTolerance",.001),
        args.value("workLimit",size_t{10000000}),args.value("includePeers",false));
}
}
Json SceneImportService::apply(EditorContext& context,const SceneImportProposal& proposal){
 if(!context.isProject()||context.scenePath().extension()!=".azurelevel")throw EditRejection("Scene exchange requires a project level document");
 for(const auto& [path,fingerprint]:proposal.sourceFingerprints)if(assetTransferFingerprint(path)!=fingerprint)throw EditRejection("Scene source changed while importing; retry");
 const auto reference=portable(context,proposal.source);auto existing=context.levelDocument();auto imports=existing.value("sceneImports",Json::object());
 const auto key=proposal.sourceId;const auto old=imports.value(key,Json::object());auto mapping=old.value("nodeMap",Json::object());auto resourceMap=old.value("resourceMap",Json::object());
 if(!old.empty()&&old.at("source")!=reference)throw EditRejection("Source ID belongs to another exchange package");
 const auto current=nodeTable(existing);std::set<std::string> oldNodes,oldLights;
 if(!old.empty()){
  for(const auto& [id,baseline]:old.at("baseline").items()){oldNodes.insert(id);if(!current.contains(id)||current.at(id)!=baseline)throw EditRejection("Scene reimport conflict: edited or deleted node "+id);}
  for(const auto& node:context.scene_.nodes)if(!oldNodes.count(node.id)&&oldNodes.count(node.parentId))throw EditRejection("Scene reimport conflict: locally attached child");
  for(const auto& baseline:old.at("lights")){const auto id=baseline.at("id").get<std::string>();oldLights.insert(id);auto found=std::find_if(existing.at("lights").begin(),existing.at("lights").end(),[&](const auto& value){return value.at("id")==id;});if(found==existing.at("lights").end()||*found!=baseline)throw EditRejection("Scene reimport conflict: edited light");}
 }
 // Asset identities are already registered by the project content service.
 // This transaction writes document state only; rejected proposals cannot publish files.
 std::map<std::string,std::string> modelAssets;
 for(const auto& resource:proposal.scene.resources){
  const auto asset=context.assets().idForPath(portable(context,resource.path));if(asset.empty())throw EditRejection("Refresh project assets before scene import");
  if(!resourceMap.contains(resource.id))resourceMap[resource.id]="exchange-resource-"+newDocumentIdentity();
  const auto id=resourceMap.at(resource.id).get<std::string>();auto found=std::find_if(context.scene_.resources.begin(),context.scene_.resources.end(),[&](const auto& item){return item.id==id;});
  if(found==context.scene_.resources.end())context.scene_.resources.push_back({id,"gltf",resource.path});else if(found->path!=resource.path)throw EditRejection("Scene reimport conflict: resource reference changed");
  modelAssets.emplace(resource.id,asset);
  context.resourceReferences_[resource.path]=asset;
 }
 for(const auto& node:proposal.scene.nodes)if(!mapping.contains(node.id))mapping[node.id]="exchange-node-"+newDocumentIdentity();
 context.scene_.nodes.erase(std::remove_if(context.scene_.nodes.begin(),context.scene_.nodes.end(),[&](const auto& node){return oldNodes.count(node.id)!=0;}),context.scene_.nodes.end());
 context.scene_.lights.erase(std::remove_if(context.scene_.lights.begin(),context.scene_.lights.end(),[&](const auto& light){return oldLights.count(light.id)!=0;}),context.scene_.lights.end());
 for(const auto& id:oldNodes)context.components_.erase(id);
 auto activeMap=Json::object();
 std::map<std::string,Json> meshBodies;
 for(auto node:proposal.scene.nodes){const auto sourceId=node.id;node.id=mapping.at(sourceId).get<std::string>();activeMap[sourceId]=node.id;
  if (proposal.automaticMeshNodes.count(sourceId)) {
      auto body=runtimeComponentRegistry().defaults("azure.rigid-body");
      body["data"]["shape"]="mesh";
      body["data"]["mesh"]=modelAssets.at(node.resourceId);
      context.components_[node.id]["azure.rigid-body"]=std::move(body);
  }
  if(!node.parentId.empty())node.parentId=mapping.at(node.parentId).get<std::string>();if(!node.resourceId.empty())node.resourceId=resourceMap.at(node.resourceId).get<std::string>();
  if(const auto components=proposal.components.find(sourceId);components!=proposal.components.end())for(const auto& [type,value]:components->second.items()){
   if (type=="azure.rigid-body") {
       runtimeComponentRegistry().validate(type,value);
       context.components_[node.id][type]=value;
       continue;
   }
   auto fields=runtimeComponentRegistry().defaults(type);fields["data"].update(value.at("data"));context.components_[node.id][type]=std::move(fields);
  }
  const auto installed=context.components_.find(node.id);
  if (installed!=context.components_.end() && installed->second.contains("azure.rigid-body")) {
      const auto& body=installed->second.at("azure.rigid-body");
      if (body.at("data").value("shape",std::string{})=="mesh") meshBodies.emplace(sourceId,body);
  }
  context.scene_.nodes.push_back(std::move(node));
 }
 if (!meshBodies.empty()) {
     RuntimeLifecycle validation;
     validation.loadScene(proposal.scene);
     for (const auto& [id,body]:meshBodies)
         runtimeComponentRegistry().install("azure.rigid-body",validation.world(),validation.entity(id),body);
     PhysicsWorld physics;
     physics.setMeshResolver(collisionMeshAssets(context.assets()));
     physics.validateScene(validation);
 }
 auto lightMap=old.value("lightMap",Json::object());std::set<std::string> importedLights;
 for(auto light:proposal.scene.lights){if(!lightMap.contains(light.id))lightMap[light.id]="exchange-light-"+newDocumentIdentity();light.id=lightMap.at(light.id).get<std::string>();light.nodeId=mapping.at(light.nodeId).get<std::string>();importedLights.insert(light.id);context.scene_.lights.push_back(light);}
 context.refreshMaterialBindings();context.rebuildEntities();context.selectNodes({});
 const auto updated=context.levelDocument();auto baseline=Json::object();for(const auto& node:updated.at("nodes"))for(const auto& [sourceId,id]:activeMap.items()){(void)sourceId;if(node.at("id")==id)baseline[id.get<std::string>()]=node;}
 auto lightBaseline=Json::array();for(const auto& light:updated.at("lights"))if(importedLights.count(light.at("id").get<std::string>()))lightBaseline.push_back(light);
 imports[key]={{"source",reference},{"nodeMap",activeMap},{"resourceMap",resourceMap},{"lightMap",lightMap},{"baseline",baseline},{"lights",lightBaseline},{"diagnostics",proposal.diagnostics}};
 if (proposal.collisionImport) imports[key]["collisionImport"]=*proposal.collisionImport;
 context.sourceLevel_["sceneImports"]=std::move(imports);
 return {{"sourceId",key},{"nodeMap",activeMap},{"resources",proposal.scene.resources.size()},{"diagnostics",proposal.diagnostics}};
}
Json SceneImportService::collisionBindings(EditorContext& context,const Json& args,bool applyChanges) {
    if (!context.isProject() || context.scenePath().extension()!=".azurelevel")
        throw EditRejection("Collision authoring requires a project level");
    const auto path=std::filesystem::u8path(args.at("path").get<std::string>());
    const auto reference=portable(context,path);
    const auto proposal=readSceneExchange(path,{},true);
    const auto policy=proposal.collisionImport.value_or(Json::object());
    if (!policy.contains("includeLayers") && !policy.contains("includeRoots"))
        throw EditRejection("Mark the collision layers or source subtrees before applying a batch");
    const auto doc=context.levelDocument();
    const auto& record=doc.at("sceneImports").at(proposal.sourceId);
    if (record.at("source")!=reference) throw EditRejection("Imported package path changed");
    const auto& mapping=record.at("nodeMap");
    const auto current=nodeTable(doc);
    std::set<std::string> scope;
    if (args.contains("nodes")) {
        for (const auto& id:args.at("nodes"))
            if (!scope.insert(id.get<std::string>()).second) throw EditRejection("Duplicate source selection");
    }
    const auto excluded=policy.value("excludeNodes",std::set<std::string>{});
    const auto covered=policy.value("coveredNodes",std::set<std::string>{});
    std::map<std::string,std::string> assets,levelAssets;
    for (const auto& resource:proposal.scene.resources)
        assets[resource.id]=context.assets().idForPath(portable(context,resource.path));
    for (const auto& resource:doc.at("resources"))
        levelAssets.emplace(resource.at("id").get<std::string>(),resource.at("asset").get<std::string>());
    Json rows=Json::array(),changes=Json::object();
    std::map<std::string,std::set<std::string>> models;
    std::map<std::string,std::size_t> counts;
    constexpr auto body="azure.rigid-body";
    for (const auto& node:proposal.scene.nodes) {
        if (node.resourceId.empty() || (args.contains("nodes") && !scope.erase(node.id))) continue;
        const auto model=assets.at(node.resourceId);
        const auto id=mapping.value(node.id,std::string{});
        const auto authored=proposal.components.find(node.id);
        const bool explicitBody=authored!=proposal.components.end() && authored->second.contains(body);
        const auto classify=[&]() -> std::string {
            if (id.empty() || !current.contains(id)) return "deletedOrUnmapped";
            const auto& draw=current.at(id);
            const auto& parts=draw.at("components");
            const auto& base=record.at("baseline").at(id);
            if (parts.contains(body)) {
                const auto& original=base.at("components");
                if (!original.contains(body) || original.at(body)!=parts.at(body)) return "localBinding";
                return "existing";
            }
            if (covered.count(node.id)) return "covered";
            if (excluded.count(node.id)) return "excluded";
            if (!explicitBody && !proposal.automaticMeshNodes.count(node.id)) return "unselectedOrIneligible";
            const auto resource=levelAssets.find(draw.at("resourceId").get<std::string>());
            if (model.empty() || base.at("components").contains(body)
                || draw.at("resourceId")!=base.at("resourceId") || resource==levelAssets.end() || resource->second!=model)
                return "conflict";
            if (parts.contains("azure.renderable") && !parts.at("azure.renderable").at("data").value("visible",true)) return "excluded";
            for (auto ancestor=id;!ancestor.empty();) {
                const auto& parent=current.at(ancestor);
                const auto& c=parent.at("components");
                if (c.contains("azure.animator") || c.contains("azure.character") || c.contains("azure.script"))
                    return "excluded";
                if (c.contains(body)) {
                    const auto& rigid=c.at(body).at("data");
                    if (rigid.value("dynamic",false) || rigid.value("kinematic",false)) return "excluded";
                }
                ancestor=parent.value("parentId",std::string{});
            }
            auto rigid=runtimeComponentRegistry().defaults(body);
            if (explicitBody) {
                rigid=authored->second.at(body);
                const auto& data=rigid.at("data");
                if (data.value("shape",std::string{})!="mesh" || data.value("dynamic",false) || data.value("kinematic",false)) return "excluded";
            }
            else { rigid["data"]["shape"]="mesh"; rigid["data"]["mesh"]=model; }
            runtimeComponentRegistry().validate(body,rigid);
            changes[id]=std::move(rigid);
            return "bind";
        };
        const auto state=classify();
        rows.push_back({{"source",node.id},{"node",id},{"model",model},{"status",state}});
        ++counts[state];models[state].insert(model);
    }
    if (!scope.empty()) throw EditRejection("Selection contains an unknown or non-mesh source node");
    Json summary=Json::object();
    for (const auto& [state,count]:counts) summary[state]={{"instances",count},{"models",models[state].size()}};
    Json result={{"members",rows},{"summary",summary},{"changes",changes.size()}};
    if (!applyChanges) return result;
    if (counts.count("conflict")) throw EditRejection("Local mesh or collision edits conflict; inspect the batch preview");
    for (const auto& [file,fingerprint]:proposal.sourceFingerprints)
        if (assetTransferFingerprint(file)!=fingerprint) throw EditRejection("Collision source changed; retry");
    if (!changes.empty()) {
        for (const auto& [id,rigid]:changes.items()) context.components_[id][body]=rigid;
        RuntimeLifecycle runtime;
        runtime.loadScene(context.scene());
        for (const auto& [id,c]:context.runtimeComponents()) installComponents(runtime.world(),runtime.entity(id),c);
        const auto shapes=inspectCollisionShapes(runtime,collisionMeshAssets(context.assets()));
        result["meshBodies"]=shapes.first;result["distinctShapes"]=shapes.second;
        auto& baseline=context.sourceLevel_["sceneImports"][proposal.sourceId]["baseline"];
        for (const auto& [id,rigid]:changes.items()) baseline[id]["components"][body]=rigid;
        context.rebuildEntities();
    }
    return result;
}
std::string SceneImportService::start(EditorSession& session,const std::filesystem::path& source){
 if(!session.context_->isProject()||session.playing()||session.building())throw EditRejection("Scene import requires an idle project");
 const auto captured=session.context_;const auto version=captured->documentVersion();const auto assetVersion=captured->assets().version();(void)portable(*captured,source);
 auto cancelled=std::make_shared<std::atomic<bool>>(false);
 auto future=std::make_shared<std::future<SceneImportProposal>>(std::async(std::launch::async,[source,cancelled]{
  return readSceneExchange(source,[cancelled]{return cancelled->load();},true);
 }));
 return session.tasks_->add("scene.import",source.u8string(),{
  []{return .5F;},[future]{return future->wait_for(std::chrono::seconds(0))==std::future_status::ready;},
  [&session,captured,version,assetVersion,cancelled,future]{auto proposal=future->get();if(cancelled->load())throw EditRejection("Scene import cancelled");if(session.context_!=captured||captured->documentVersion()!=version||captured->assets().version()!=assetVersion)throw EditRejection("Scene document or asset database changed while importing; retry");
   EditTransaction transaction(*captured);auto result=apply(transaction.candidate(),proposal);transaction.validate();transaction.commit({});session.assetReloadRequested_=true;return result;
  },[cancelled]{cancelled->store(true);}});
}
void registerSceneImportOperations(EditRegistry& registry,EditorSession& session){
 const Json schema={{"type","object"},{"properties",{{"path",{{"type","string"}}}}},{"required",{"path"}}};
 registry.add({"scene.import",1,schema,true,true,true},[](EditorContext& context,const Json& args){const auto proposal=readSceneExchange(std::filesystem::u8path(args.at("path").get<std::string>()),{},true);return SceneImportService::apply(context,proposal);});
 auto batchSchema=schema;
 const Json ids={{"type","array"},{"items",{{"type","string"}}}};
 const Json coverage={{"type","object"},{"required",{"nodes","references"}},{"properties",{
     {"nodes",ids},{"references",ids},{"includePeers",{{"type","boolean"}}},
     {"planeTolerance",{{"type","number"},{"minimum",0},{"maximum",.01}}},
     {"workLimit",{{"type","integer"},{"minimum",1},{"maximum",50000000}}}}}};
 registry.add({"scene.collision-coverage",1,coverage,false,false,true},inspectCoverage);
 batchSchema["properties"]["nodes"]={{"type","array"},{"items",{{"type","string"}}}};
 registry.add({"scene.collision-preview",1,batchSchema,false,false,true},[](EditorContext& c,const Json& a){return SceneImportService::collisionBindings(c,a,false);});
 registry.add({"scene.collision-apply",1,batchSchema,true,true,true},[](EditorContext& c,const Json& a){return SceneImportService::collisionBindings(c,a,true);});
 registry.add({"scene.import-start",1,schema,false,false,true},[&session](EditorContext&,const Json& args)->Json{return {{"task",SceneImportService::start(session,std::filesystem::u8path(args.at("path").get<std::string>()))}};});
}
}
